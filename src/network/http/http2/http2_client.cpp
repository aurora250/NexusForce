#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/http2/http2_client.hpp>
#include <NeForce/network/http/http_constants.hpp>
#include <NeForce/network/util/url.hpp>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <poll.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr auto h2_read_chunk_size = 16_KB;
    constexpr milliseconds h2_max_wait_slice = 60000;
    constexpr auto h2_max_upgrade_head_size = 16_KB;
    // Hard cap for a received header block regardless of the advertised SETTINGS_MAX_HEADER_LIST_SIZE.
    constexpr auto h2_max_received_header_block = 256_KB;

    bool wait_socket_readable(const socket_base& socket, const milliseconds timeout) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(socket.native_handle(), &read_set);
        ::timeval wait_time{};
        wait_time.tv_sec = static_cast<int>(timeout.count()) / 1000;
        wait_time.tv_usec = static_cast<long>((static_cast<int>(timeout.count()) % 1000) * 1000);
        return ::select(0, &read_set, nullptr, nullptr, &wait_time) > 0;
#else
        ::pollfd descriptor{};
        descriptor.fd = socket.native_handle();
        descriptor.events = POLLIN;
        return ::poll(&descriptor, 1, static_cast<int>(timeout.count())) > 0;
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
            if (!is_digit(c) && c != '.') {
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

    // RFC 7540 §7: these GOAWAY codes describe a peer that is still able to serve a new connection.
    bool is_retryable_goaway(const http2_error code) noexcept {
        return code == http2_error::no_error || code == http2_error::refused_stream ||
               code == http2_error::enhance_your_calm || code == http2_error::cancel;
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
    local_settings_.set(http2_settings_id::enable_push, static_cast<uint32_t>(config_.enable_push));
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
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
    config_ = move(cfg);
    apply_config();
    if (connected_) {
        close();
    }
}

const http2_client::config& http2_client::get_config() const noexcept { return config_; }

void http2_client::set_ssl_context(ssl_context ctx) {
    lock<recursive_mutex> lk(mutex_);
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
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
    } catch (...) {
        return;
    }
    streams_.clear();
    stream_order_.clear();
    pending_.clear();
    pending_head_ = 0;
    batch_results_.clear();
    finalized_ = 0;
    orphan_header_block_.clear();
    pending_input_.clear();
    outbound_.clear();
    remote_settings_ = http2_settings();
    receive_connection_window_ = local_settings_.initial_window_size();
    next_stream_id_ = 1;
    last_used_stream_id_ = 0;
    header_block_stream_ = 0;
    header_block_end_stream_ = false;
    streaming_stream_id_ = 0;
    preface_sent_ = false;
    h2c_upgrade_pending_ = false;
    awaiting_peer_settings_ = true;
    peer_settings_acked_ = false;
    goaway_received_ = false;
    goaway_last_stream_id_ = 0;
    goaway_error_ = http2_error::no_error;
    connection_failed_ = false;
    fatal_error_ = false;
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
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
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
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
    if (client_.is_connected()) {
        if (connected_ && preface_sent_ && !connection_failed_ && !goaway_received_) {
            try {
                http2_goaway_frame goaway;
                // Server push is disabled, so there are no peer-initiated streams to acknowledge.
                goaway.last_stream_id = 0;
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

uint32_t http2_client::active_stream_count() const noexcept { return static_cast<uint32_t>(streams_.size()); }

bool http2_client::goaway_received() const noexcept { return goaway_received_; }

uint32_t http2_client::goaway_last_stream_id() const noexcept { return goaway_last_stream_id_; }

http2_failure_kind http2_client::last_failure_kind() const noexcept { return last_failure_kind_; }

http2_error http2_client::last_failure_error() const noexcept { return last_failure_error_; }

uint32_t http2_client::last_failure_stream_id() const noexcept { return last_failure_stream_id_; }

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
    entries.push_back({http2_settings_id::enable_push, static_cast<uint32_t>(config_.enable_push)});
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
    outbound_.insert(outbound_.end(), frame);
}

void http2_client::flush_output() {
    if (outbound_.empty()) {
        return;
    }
    byte_vector bytes;
    bytes.swap(outbound_);
    send_bytes(bytes);
}

bool http2_client::wait_readable_once(const milliseconds timeout) const {
    if (!client_.is_connected()) {
        return false;
    }
    return wait_socket_readable(client_.socket(), timeout);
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
    auto remaining = time_cast<milliseconds>(deadline - now);
    if (remaining.count() <= 0) {
        return false;
    }
    remaining = min<milliseconds>(remaining, h2_max_wait_slice);
    if (!wait_readable_once(static_cast<int>(remaining.count()))) {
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

string http2_client::receive_http1_head(const steady_clock::time_point deadline, response_sink* sink) {
    string head;
    char buffer[2048];
    while (true) {
        if (sink != nullptr && sink->cancelled_()) {
            NEFORCE_THROW_EXCEPTION(http_exception("Aborted"));
        }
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
        auto remaining = time_cast<milliseconds>(deadline - now);
        if (remaining.count() <= 0) {
            throw_timeout();
        }
        remaining = min(remaining, sink != nullptr ? milliseconds{50} : h2_max_wait_slice);
        if (!wait_readable_once(static_cast<int>(remaining.count()))) {
            if (sink != nullptr) {
                continue;
            }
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

http2_client::stream_state* http2_client::find_stream(const uint32_t stream_id) noexcept {
    const auto it = streams_.find(stream_id);
    return it == streams_.end() ? nullptr : it->second.get();
}

void http2_client::erase_stream(const uint32_t stream_id) {
    streams_.erase(stream_id);
    for (size_t i = 0; i < stream_order_.size(); ++i) {
        if (stream_order_[i] == stream_id) {
            stream_order_.erase(stream_order_.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    }
}

void http2_client::send_window_update(const uint32_t stream_id, const byte_size increment) {
    if (increment.is_zero()) {
        return;
    }
    http2_window_update_frame frame;
    frame.stream_id = stream_id;
    frame.window_size_increment = increment;
    write_frame(http2_framer::encode_window_update_frame(frame));
}

void http2_client::send_rst_stream(const uint32_t stream_id, const http2_error code) {
    http2_rst_stream_frame frame;
    frame.stream_id = stream_id;
    frame.error_code = code;
    write_frame(http2_framer::encode_rst_stream_frame(frame));
}

void http2_client::handle_frame(const http2_frame_type type, const http2_flag flags, const uint32_t stream_id,
                                const byte_t* payload, const size_t len) {
    if (connection_failed_ || fatal_error_) {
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
        send_rst_stream(stream_id, http2_error::protocol_error);
        fail_stream(stream_id, http2_failure_kind::stream_reset, http2_error::protocol_error, false,
                    "WINDOW_UPDATE with zero increment");
        return;
    }
    if (stream_id != 0 && find_stream(stream_id) == nullptr) {
        if (stream_id > last_used_stream_id_) {
            connection_error(http2_error::protocol_error, "WINDOW_UPDATE on idle stream");
        }
        return;
    }
    if (!send_flow_control_.add_window(stream_id, increment)) {
        if (stream_id == 0) {
            connection_error(http2_error::flow_control_error, "connection window overflow");
        }
        send_rst_stream(stream_id, http2_error::flow_control_error);
        fail_stream(stream_id, http2_failure_kind::stream_reset, http2_error::flow_control_error, false,
                    "stream window overflow");
    }
}

void http2_client::handle_goaway_frame(const uint32_t /*stream_id*/, const byte_t* payload, const size_t len) {
    if (len < 8) {
        connection_error(http2_error::frame_size_error, "GOAWAY length is less than 8");
    }
    goaway_received_ = true;
    goaway_last_stream_id_ = endian::read_be32(payload) & 0x7FFFFFFF;
    goaway_error_ = static_cast<http2_error>(endian::read_be32(payload + 4));

    const bool retryable = is_retryable_goaway(goaway_error_);
    const http2_failure_kind kind = retryable ? http2_failure_kind::goaway_retryable : http2_failure_kind::goaway_fatal;
    last_failure_kind_ = kind;
    last_failure_error_ = goaway_error_;
    last_failure_stream_id_ = 0;

    // Streams above last_stream_id will never be processed by the peer; those at or below may still finish.
    vector<uint32_t> aborted;
    for (const auto& entry: streams_) {
        if (entry.first > goaway_last_stream_id_) {
            aborted.push_back(entry.first);
        }
    }
    for (const uint32_t stream_id: aborted) {
        fail_stream(stream_id, kind, goaway_error_, retryable, "GOAWAY received from peer");
    }
    fail_pending_requests(kind, goaway_error_, retryable, "GOAWAY received before the stream was opened");
}

void http2_client::handle_rst_stream_frame(const uint32_t stream_id, const byte_t* payload, const size_t len) {
    if (len != 4) {
        connection_error(http2_error::frame_size_error, "RST_STREAM length is not 4");
    }
    if (stream_id == 0) {
        connection_error(http2_error::protocol_error, "RST_STREAM on stream 0");
    }
    const auto code = static_cast<http2_error>(endian::read_be32(payload));
    if (find_stream(stream_id) == nullptr) {
        if (stream_id > last_used_stream_id_) {
            connection_error(http2_error::protocol_error, "RST_STREAM on idle stream");
        }
        return;
    }
    const bool retryable = code == http2_error::refused_stream || code == http2_error::enhance_your_calm;
    fail_stream(stream_id, http2_failure_kind::stream_reset, code, retryable, "stream reset by peer");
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
    if (stream_id == 0 || (stream_id & 1U) == 0 || header_block_stream_ != 0) {
        connection_error(http2_error::protocol_error, "unexpected HEADERS frame");
    }
    http2_headers_payload parsed;
    auto parse_error = http2_error::no_error;
    if (!http2_framer::parse_headers_payload(flags, payload, len, parsed, parse_error)) {
        connection_error(parse_error, "invalid HEADERS payload");
    }

    stream_state* state = find_stream(stream_id);
    byte_vector& block = state != nullptr ? state->header_block : orphan_header_block_;
    block.insert(block.end(), parsed.header_block.begin(), parsed.header_block.end());
    if (block.size() > h2_max_received_header_block.bytes()) {
        connection_error(http2_error::enhance_your_calm, "HTTP/2 header block exceeds the local limit");
    }
    header_block_end_stream_ = (flags & http2_flag::end_stream) != http2_flag::none;
    if ((flags & http2_flag::end_headers) != http2_flag::none) {
        finish_header_block(stream_id, header_block_end_stream_);
    } else {
        header_block_stream_ = stream_id;
    }
}

void http2_client::handle_continuation_frame(const http2_flag flags, const uint32_t stream_id, const byte_t* payload,
                                             const size_t len) {
    if (header_block_stream_ == 0 || stream_id != header_block_stream_) {
        connection_error(http2_error::protocol_error, "CONTINUATION frame for a stream without an open header block");
    }
    stream_state* state = find_stream(stream_id);
    byte_vector& block = state != nullptr ? state->header_block : orphan_header_block_;
    block.insert(block.end(), payload, payload + len);
    if (block.size() > h2_max_received_header_block.bytes()) {
        connection_error(http2_error::enhance_your_calm, "HTTP/2 header block exceeds the local limit");
    }
    if ((flags & http2_flag::end_headers) != http2_flag::none) {
        finish_header_block(stream_id, header_block_end_stream_);
    }
}

void http2_client::finish_header_block(const uint32_t stream_id, const bool end_stream) {
    header_block_stream_ = 0;
    header_block_end_stream_ = false;

    stream_state* state = find_stream(stream_id);
    byte_vector block;
    if (state != nullptr) {
        block.swap(state->header_block);
    } else {
        block.swap(orphan_header_block_);
    }

    vector<hpack_header_field> fields;
    if (!block.empty()) {
        auto decode_error = hpack_error::none;
        if (!decoder_.decode(block.data(), block.size(), fields, decode_error)) {
            connection_error(http2_error::compression_error, "HPACK decoding failed");
        }
    }
    if (state == nullptr) {
        // Decoded only to keep the connection-wide HPACK dynamic table in sync.
        return;
    }

    if (!state->response_headers_received) {
        apply_response_headers(*state, fields);
        if (state->response.status >= 100 && state->response.status < 200) {
            // RFC 9113 §8.1: informational responses precede the final response and never end the stream.
            if (end_stream) {
                connection_error(http2_error::protocol_error, "informational response ended the stream");
            }
            state->response.status = 0;
            state->response.status_message.clear();
            state->response.headers.clear();
            return;
        }
        state->response_headers_received = true;
        if (auto* sink = state->sink_) {
            sink->progress_ = steady_clock::now();
            // Deliver user callbacks without holding the connection mutex so a slow or concurrent callback
            // cannot block other users of this client. The batch guard keeps other API calls out meanwhile.
            callback_window_ = true;
            mutex_.unlock();
            bool keep = false;
            try {
                keep = sink->on_headers_(state->response);
            } catch (...) {
                mutex_.lock();
                callback_window_ = false;
                throw;
            }
            mutex_.lock();
            callback_window_ = false;
            if (!keep) {
                cancel_observed_stream(stream_id);
                return;
            }
        }
    } else {
        apply_response_trailers(*state, fields);
        if (!end_stream) {
            connection_error(http2_error::protocol_error, "trailing HEADERS without END_STREAM");
        }
    }
    if (end_stream) {
        complete_stream(stream_id);
    }
}

void http2_client::apply_response_headers(stream_state& state, const vector<hpack_header_field>& fields) {
    bool status_found = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            if (!parse_status_code(field.value.view(), state.response.status)) {
                connection_error(http2_error::protocol_error, "invalid :status value");
            }
            status_found = true;
            continue;
        }
        if (field.name.starts_with(":")) {
            connection_error(http2_error::protocol_error, "unexpected pseudo-header in response");
        }
        state.response.headers[field.name].push_back(field.value);
    }
    if (!status_found) {
        connection_error(http2_error::protocol_error, "response HEADERS missing :status");
    }
    state.response.status_message = http_status_message(static_cast<http_status>(state.response.status));
}

void http2_client::apply_response_trailers(stream_state& state, const vector<hpack_header_field>& fields) {
    for (const auto& field: fields) {
        if (field.name.starts_with(":")) {
            connection_error(http2_error::protocol_error, "pseudo-header in response trailers");
        }
        state.response.trailers[field.name].push_back(field.value);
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
    const byte_size flow_length = len > http2_max_window_size ? http2_max_window_size : len;
    if (flow_length > receive_connection_window_) {
        connection_error(http2_error::flow_control_error, "DATA exceeded the connection receive window");
    }
    receive_connection_window_ -= flow_length;
    send_window_update(0, flow_length);
    receive_connection_window_ += flow_length;

    stream_state* state = find_stream(stream_id);
    if (state == nullptr) {
        if (stream_id > last_used_stream_id_) {
            connection_error(http2_error::protocol_error, "DATA on an idle stream");
        }
        return;
    }
    if (!state->response_headers_received) {
        connection_error(http2_error::protocol_error, "DATA before response HEADERS");
    }
    if (flow_length > state->receive_window) {
        send_rst_stream(stream_id, http2_error::flow_control_error);
        fail_stream(stream_id, http2_failure_kind::stream_reset, http2_error::flow_control_error, false,
                    "stream receive window exceeded");
        return;
    }
    state->receive_window -= flow_length;
    const auto max_body = config_.max_response_size.bytes();
    if (data.size() > max_body - state->received_body_size_) {
        send_rst_stream(stream_id, http2_error::cancel);
        fail_stream(stream_id, http2_failure_kind::stream_reset, http2_error::cancel, false,
                    "HTTP/2 response body exceeds the configured limit");
        return;
    }
    state->received_body_size_ = state->received_body_size_ + data.size();
    if (!data.empty()) {
        const string_view chunk(reinterpret_cast<const char*>(data.data()), data.size());
        if (auto* sink = state->sink_) {
            // See finish_header_block: user callbacks run outside the connection mutex.
            callback_window_ = true;
            mutex_.unlock();
            bool keep = false;
            try {
                keep = sink->on_data_(chunk);
            } catch (...) {
                mutex_.lock();
                callback_window_ = false;
                throw;
            }
            mutex_.lock();
            callback_window_ = false;
            if (!keep) {
                cancel_observed_stream(stream_id);
                return;
            }
            sink->progress_ = steady_clock::now();
        } else {
            const uint64_t max_batch = config_.max_batch_response_bytes.bytes();
            if (data.size() > max_batch || batch_body_bytes_ > max_batch - data.size()) {
                send_rst_stream(stream_id, http2_error::cancel);
                fail_stream(stream_id, http2_failure_kind::stream_reset, http2_error::cancel, false,
                            "HTTP/2 batch response memory limit exceeded");
                return;
            }
            batch_body_bytes_ = batch_body_bytes_ + data.size();
            state->response.body.append(chunk);
        }
    }
    send_window_update(stream_id, flow_length);
    state->receive_window += flow_length;
    if ((flags & http2_flag::end_stream) != http2_flag::none) {
        complete_stream(stream_id);
    }
}

void http2_client::cancel_observed_stream(const uint32_t stream_id) {
    auto* state = find_stream(stream_id);
    if (state == nullptr) {
        return;
    }
    const size_t result_index = state->result_index;
    send_rst_stream(stream_id, http2_error::cancel);
    fail_stream(stream_id, http2_failure_kind::stream_reset, http2_error::cancel, false, "Aborted");
    batch_results_[result_index].stream_completion = http_stream_completion::cancelled;
}

void http2_client::complete_stream(const uint32_t stream_id) {
    stream_state* state = find_stream(stream_id);
    if (state == nullptr) {
        return;
    }
    http2_client_response& result = batch_results_[state->result_index];
    result = move(state->response);
    result.ok = true;
    result.failure = http2_failure_kind::none;
    result.stream_error = http2_error::no_error;
    result.retryable = false;
    result.stream_id = stream_id;
    ++finalized_;
    erase_stream(stream_id);
}

void http2_client::fail_stream(const uint32_t stream_id, const http2_failure_kind kind, const http2_error code,
                               const bool retryable, const string_view message) {
    stream_state* state = find_stream(stream_id);
    if (state == nullptr) {
        return;
    }
    http2_client_response& result = batch_results_[state->result_index];
    result = state->sink_ == nullptr ? http2_client_response{} : move(state->response);
    result.stream_id = stream_id;
    result.ok = false;
    result.failure = kind;
    result.stream_error = code;
    result.retryable = retryable;
    result.error_message = string(message);
    last_failure_kind_ = kind;
    last_failure_error_ = code;
    last_failure_stream_id_ = stream_id;
    ++finalized_;
    erase_stream(stream_id);
}

void http2_client::fail_pending_requests(const http2_failure_kind kind, const http2_error code, const bool retryable,
                                         const string_view message) {
    for (size_t i = pending_head_; i < pending_.size(); ++i) {
        http2_client_response& result = batch_results_[pending_[i].result_index];
        result = http2_client_response{};
        result.ok = false;
        result.failure = kind;
        result.stream_error = code;
        result.retryable = retryable;
        result.error_message = string(message);
        ++finalized_;
    }
    pending_.clear();
    pending_head_ = 0;
}

void http2_client::fail_all_remaining(const http2_failure_kind kind, const http2_error code, const bool retryable,
                                      const string_view message) {
    vector<uint32_t> remaining;
    remaining.reserve(streams_.size());
    for (const auto& entry: streams_) {
        remaining.push_back(entry.first);
    }
    for (const uint32_t stream_id: remaining) {
        fail_stream(stream_id, kind, code, retryable, message);
    }
    fail_pending_requests(kind, code, retryable, message);
}

void http2_client::mark_timeout_failures() {
    fail_all_remaining(http2_failure_kind::timeout, http2_error::no_error, false, "HTTP/2 request timed out");
    last_failure_kind_ = http2_failure_kind::timeout;
    last_failure_error_ = http2_error::no_error;
    last_failure_stream_id_ = 0;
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
        chunk = min(chunk, static_cast<size_t>(max_frame.bytes()));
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

void http2_client::send_request_headers(stream_state& state, const bool end_stream) {
    vector<hpack_header_field> fields;
    fields.push_back({":method", state.request.method.method()});
    fields.push_back({":scheme", state.scheme});
    fields.push_back({":path", request_target(state.request)});
    fields.push_back({":authority", build_authority(state.request, state.scheme)});
    collect_regular_headers(state.request, fields);
    if (!state.request.body.empty()) {
        fields.push_back({"content-length", to_string(state.request.body.size())});
    }
    send_headers_block(state.stream_id, encoder_.encode(fields), end_stream);
    state.headers_sent = true;
    state.local_end_stream = end_stream;
    state.send_offset = 0;
}

bool http2_client::send_stream_data(stream_state& state) {
    bool wrote = false;
    for (;;) {
        if (state.local_end_stream) {
            return wrote;
        }
        const size_t remaining = state.request.body.size() - state.send_offset;
        if (remaining == 0) {
            if (!state.end_stream_requested) {
                return wrote;
            }
            http2_data_frame frame;
            frame.stream_id = state.stream_id;
            frame.end_stream = true;
            write_frame(http2_framer::encode_data_frame(frame));
            state.local_end_stream = true;
            return true;
        }

        byte_size available = send_flow_control_.window(state.stream_id);
        const byte_size connection_available = send_flow_control_.connection_window();
        if (available > connection_available) {
            available = connection_available;
        }
        if (available.is_zero()) {
            return wrote;
        }
        size_t chunk = min<size_t>(remaining, available.bytes());
        chunk = min<size_t>(chunk, remote_frame_size().bytes());
        if (chunk == 0) {
            return wrote;
        }

        http2_data_frame frame;
        frame.stream_id = state.stream_id;
        frame.data.assign(reinterpret_cast<const byte_t*>(state.request.body.data() + state.send_offset),
                          reinterpret_cast<const byte_t*>(state.request.body.data() + state.send_offset + chunk));
        frame.end_stream = state.end_stream_requested && state.send_offset + chunk == state.request.body.size();
        if (!send_flow_control_.consume(state.stream_id, byte_size{static_cast<uint64_t>(chunk)})) {
            connection_error(http2_error::flow_control_error, "send flow control underflow");
        }
        write_frame(http2_framer::encode_data_frame(frame));
        state.send_offset += chunk;
        if (frame.end_stream) {
            state.local_end_stream = true;
        }
        wrote = true;
    }
}

void http2_client::send_pending_bodies() {
    bool progress = true;
    while (progress) {
        progress = false;
        for (size_t index = 0; index < stream_order_.size(); ++index) {
            stream_state* state = find_stream(stream_order_[index]);
            if (state == nullptr || state->local_end_stream) {
                continue;
            }
            if (send_stream_data(*state)) {
                progress = true;
            }
        }
    }
}

void http2_client::open_pending_streams(response_sink* sink) {
    if (batch_results_.empty() || goaway_received_) {
        return;
    }
    const auto remote_limit = static_cast<size_t>(remote_settings_.max_concurrent_streams());
    const auto local_limit = static_cast<size_t>(local_settings_.max_concurrent_streams());
    const auto limit = local_limit > 0 ? min(remote_limit, local_limit) : remote_limit;
    while (pending_head_ < pending_.size() && streams_.size() < limit) {
        if (next_stream_id_ == 0 || next_stream_id_ > 0x7FFFFFFFU) {
            fail_pending_requests(http2_failure_kind::stream_reset, http2_error::no_error, false,
                                  "HTTP/2 stream identifier space exhausted");
            return;
        }
        pending_request entry = move(pending_[pending_head_]);
        ++pending_head_;

        auto state = make_unique<stream_state>();
        state->stream_id = next_stream_id_;
        next_stream_id_ += 2;
        state->result_index = entry.result_index;
        state->sink_ = sink;
        state->request = move(entry.request);
        state->scheme = move(entry.scheme);
        state->receive_window = local_settings_.initial_window_size();
        state->response.stream_id = state->stream_id;
        state->end_stream_requested = true;
        last_used_stream_id_ = state->stream_id;

        const uint32_t stream_id = state->stream_id;
        send_request_headers(*state, state->request.body.empty());
        stream_order_.push_back(stream_id);
        streams_[stream_id] = move(state);
    }
    if (pending_head_ >= pending_.size()) {
        pending_.clear();
        pending_head_ = 0;
    }
}

steady_clock::time_point http2_client::stream_deadline(const milliseconds timeout) const noexcept {
    milliseconds limit = timeout;
    if (limit <= milliseconds(0)) {
        limit = config_.receive_timeout > milliseconds(0) ? config_.receive_timeout : milliseconds(5000);
    }
    return steady_clock::now() + limit;
}

http2_client::stream_state* http2_client::require_stream(const uint32_t stream_id) {
    stream_state* state = find_stream(stream_id);
    if (state == nullptr) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request is not active"));
    }
    return state;
}

void http2_client::abort_streaming(const uint32_t stream_id) noexcept {
    if (streaming_stream_id_ == stream_id) {
        streaming_stream_id_ = 0;
    }
    if (find_stream(stream_id) != nullptr) {
        erase_stream(stream_id);
    }
    batch_results_.clear();
    finalized_ = 0;
}

void http2_client::flush_stream_body(const uint32_t stream_id, const steady_clock::time_point deadline,
                                     const bool wait_for_end) {
    for (;;) {
        stream_state* state = find_stream(stream_id);
        if (state == nullptr) {
            return;
        }
        static_cast<void>(send_stream_data(*state));
        flush_output();
        state = find_stream(stream_id);
        if (state == nullptr || finalized_ > 0) {
            return;
        }
        if (wait_for_end ? state->local_end_stream : state->send_offset >= state->request.body.size()) {
            return;
        }
        if (!pump_once(deadline)) {
            throw_timeout();
        }
    }
}

void http2_client::stream_begin(http2_client_stream& stream, const steady_clock::time_point deadline) {
    lock<recursive_mutex> lk(mutex_);
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
    if (streaming_stream_id_ != 0) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another streaming request"));
    }
    const http_client_request& req = stream.request_;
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
    if (!use_tls && !config_.h2c_upgrade) {
        NEFORCE_THROW_EXCEPTION(
                http_exception("HTTP/2 cleartext prior knowledge is not supported; NexusForce servers only accept "
                               "the HTTP/1.1 Upgrade: h2c handshake"));
    }
    if (!req.body.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("HTTP/2 streaming request body must be sent with send_data()"));
    }
    if (!use_tls && !connection_matches(req.host, req.port, false)) {
        NEFORCE_THROW_EXCEPTION(
                http_exception("HTTP/2 streaming requires TLS or an already established h2c connection; "
                               "the HTTP/1.1 upgrade handshake cannot carry a streamed request body"));
    }

    try {
        if (!connection_matches(req.host, req.port, use_tls)) {
            close();
            open_transport(req.host, req.port, true);
        }
        batch_results_.assign(1, http2_client_response{});
        batch_results_[0].ok = false;
        finalized_ = 0;
        pending_.clear();
        pending_head_ = 0;
        while (awaiting_peer_settings_) {
            if (!pump_once(deadline)) {
                throw_timeout();
            }
        }
        if (next_stream_id_ == 0 || next_stream_id_ > 0x7FFFFFFFU) {
            NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 stream identifier space exhausted"));
        }

        auto state = make_unique<stream_state>();
        state->stream_id = next_stream_id_;
        next_stream_id_ += 2;
        state->result_index = 0;
        state->request = req;
        state->request.body.clear();
        state->scheme = scheme;
        state->receive_window = local_settings_.initial_window_size();
        state->response.stream_id = state->stream_id;
        state->end_stream_requested = false;
        last_used_stream_id_ = state->stream_id;

        const uint32_t stream_id = state->stream_id;
        send_request_headers(*state, false);
        streams_[stream_id] = move(state);
        stream_order_.push_back(stream_id);
        streaming_stream_id_ = stream_id;
        stream.stream_id_ = stream_id;
        stream.started_ = true;
        flush_output();
    } catch (...) {
        connection_failed_ = true;
        try {
            close();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        throw;
    }
}

void http2_client::stream_write(http2_client_stream& stream, const string_view data,
                                const steady_clock::time_point deadline) {
    lock<recursive_mutex> lk(mutex_);
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
    if (streaming_stream_id_ == 0 || streaming_stream_id_ != stream.stream_id_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request is not active"));
    }
    stream_state* state = require_stream(stream.stream_id_);
    if (state->end_stream_requested || state->local_end_stream) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request has already ended"));
    }
    if (!data.empty()) {
        state->request.body.append(data);
    }
    try {
        flush_stream_body(stream.stream_id_, deadline, false);
    } catch (...) {
        connection_failed_ = true;
        try {
            close();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        throw;
    }
    if (finalized_ > 0) {
        const http2_error goaway_code = goaway_received_ ? goaway_error_ : http2_error::no_error;
        if (!batch_results_[0].ok) {
            http2_client_response result = move(batch_results_[0]);
            batch_results_.clear();
            finalized_ = 0;
            streaming_stream_id_ = 0;
            raise_failure(result, goaway_code);
        }
        // The peer completed the response early; the caller may read it now.
        stream.ended_ = true;
    }
}

void http2_client::stream_end(http2_client_stream& stream, const steady_clock::time_point deadline) {
    lock<recursive_mutex> lk(mutex_);
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
    if (streaming_stream_id_ == 0 || streaming_stream_id_ != stream.stream_id_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request is not active"));
    }
    stream_state* state = find_stream(stream.stream_id_);
    if (state == nullptr) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request is not active"));
    }
    if (!state->end_stream_requested) {
        state->end_stream_requested = true;
        try {
            flush_stream_body(stream.stream_id_, deadline, true);
        } catch (...) {
            connection_failed_ = true;
            try {
                close();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
            throw;
        }
    }
    if (finalized_ > 0 && !batch_results_[0].ok) {
        const http2_error goaway_code = goaway_received_ ? goaway_error_ : http2_error::no_error;
        http2_client_response result = move(batch_results_[0]);
        batch_results_.clear();
        finalized_ = 0;
        streaming_stream_id_ = 0;
        raise_failure(result, goaway_code);
    }
    stream.ended_ = true;
}

http2_client_response http2_client::stream_read(http2_client_stream& stream, const steady_clock::time_point deadline) {
    lock<recursive_mutex> lk(mutex_);
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
    if (streaming_stream_id_ == 0 || streaming_stream_id_ != stream.stream_id_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request is not active"));
    }
    while (finalized_ == 0) {
        bool progressed = false;
        try {
            progressed = pump_once(deadline);
        } catch (const http_exception& e) {
            // The transport dropped while streaming; surface it through the same failure classification.
            const uint32_t stream_id = streaming_stream_id_;
            http2_client_response transport_result;
            transport_result.ok = false;
            transport_result.failure =
                    last_failure_kind_ != http2_failure_kind::none ? last_failure_kind_ : http2_failure_kind::transport;
            transport_result.error_message = e.what();
            transport_result.stream_id = stream_id;
            abort_streaming(stream_id);
            raise_failure(transport_result, http2_error::no_error);
        }
        if (!progressed) {
            const uint32_t stream_id = streaming_stream_id_;
            const http2_error goaway_code = goaway_received_ ? goaway_error_ : http2_error::no_error;
            http2_client_response timeout_result;
            timeout_result.ok = false;
            timeout_result.failure = http2_failure_kind::timeout;
            timeout_result.error_message = "HTTP/2 request timed out";
            timeout_result.stream_id = stream_id;
            abort_streaming(stream_id);
            raise_failure(timeout_result, goaway_code);
        }
    }

    const http2_error goaway_code = goaway_received_ ? goaway_error_ : http2_error::no_error;
    http2_client_response result = move(batch_results_[0]);
    batch_results_.clear();
    finalized_ = 0;
    streaming_stream_id_ = 0;
    if (!result.ok) {
        raise_failure(result, goaway_code);
    }
    stream.finished_ = true;
    stream.response_ = move(result);
    return stream.response_;
}

void http2_client::stream_reset(http2_client_stream& stream, const http2_error code) {
    lock<recursive_mutex> lk(mutex_);
    if (callback_window_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
    }
    if (streaming_stream_id_ == 0 || streaming_stream_id_ != stream.stream_id_) {
        stream.finished_ = true;
        return;
    }
    const uint32_t stream_id = stream.stream_id_;
    try {
        if (client_.is_connected() && preface_sent_) {
            send_rst_stream(stream_id, code);
            flush_output();
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
    abort_streaming(stream_id);
    stream.finished_ = true;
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

void http2_client::send_h2c_upgrade_head(const http_client_request& req, const string& scheme) {
    vector<hpack_header_field> regular;
    collect_regular_headers(req, regular);

    http2_settings_frame settings;
    settings.entries = local_settings_entries();
    byte_vector settings_payload;
    settings_payload.reserve(settings.entries.size() * 6);
    byte_writer settings_writer(settings_payload);
    for (const auto& entry: settings.entries) {
        settings_writer.write_be16(static_cast<uint16_t>(entry.id));
        settings_writer.write_be32(entry.value);
    }
    // RFC 7540 §3.2.1: HTTP2-Settings is base64url without padding.
    const string settings_b64 = base64::encode_url(settings_payload.view(), false);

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
}

void http2_client::begin_h2c_upgrade(const http_client_request& req, const string& scheme,
                                     const steady_clock::time_point deadline, response_sink* sink) {
    send_h2c_upgrade_head(req, scheme);

    const string response_head = receive_http1_head(deadline, sink);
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

    // RFC 7540 §3.2: the HTTP/1.1 request that triggered the upgrade becomes stream 1.
    auto state = make_unique<stream_state>();
    state->stream_id = 1;
    state->sink_ = sink;
    state->result_index = 0;
    state->request = req;
    state->scheme = scheme;
    state->send_offset = req.body.size();
    state->headers_sent = true;
    state->local_end_stream = true;
    state->end_stream_requested = true;
    state->receive_window = local_settings_.initial_window_size();
    state->response.stream_id = 1;
    last_used_stream_id_ = 1;
    next_stream_id_ = 3;
    stream_order_.push_back(1);
    streams_[1] = move(state);
}

void http2_client::run_batch(const steady_clock::time_point deadline, const milliseconds idle_timeout,
                             response_sink* sink) {
    // Never open streams before the peer SETTINGS reveal its concurrency limit and initial window.
    while (awaiting_peer_settings_) {
        if (sink != nullptr && sink->cancelled_()) {
            for (const auto& entry: streams_) {
                batch_results_[entry.second->result_index].stream_completion = http_stream_completion::cancelled;
            }
            fail_all_remaining(http2_failure_kind::stream_reset, http2_error::cancel, false, "Aborted");
            batch_results_.front().stream_completion = http_stream_completion::cancelled;
            return;
        }
        const auto read_deadline = sink != nullptr ? min(deadline, steady_clock::now() + milliseconds(50)) : deadline;
        bool made_progress = false;

        try {
            made_progress = pump_once(read_deadline);
        } catch (const exception&) {
            if (goaway_received_ && !fatal_error_) {
                const bool retryable = is_retryable_goaway(goaway_error_);
                fail_all_remaining(retryable ? http2_failure_kind::goaway_retryable : http2_failure_kind::goaway_fatal,
                                   goaway_error_, retryable, "connection closed after GOAWAY");
                connection_failed_ = true;
                connected_ = false;
                try {
                    client_.disconnect();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // ignore
                }
                return;
            }
            throw;
        }

        if (!made_progress && (sink == nullptr || steady_clock::now() >= deadline)) {
            mark_timeout_failures();
            connection_failed_ = true;
            connected_ = false;
            try {
                client_.disconnect();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
            return;
        }
    }

    for (;;) {
        if (sink != nullptr && sink->cancelled_()) {
            if (!streams_.empty()) {
                cancel_observed_stream(streams_.begin()->first);
                flush_output();
            }
            fail_pending_requests(http2_failure_kind::stream_reset, http2_error::cancel, false, "Aborted");
            batch_results_.front().stream_completion = http_stream_completion::cancelled;
            return;
        }
        open_pending_streams(sink);
        send_pending_bodies();
        flush_output();
        if (finalized_ >= batch_results_.size()) {
            return;
        }

        const auto expires = sink != nullptr && sink->progress_ != steady_clock::time_point{}
                                     ? sink->progress_ + idle_timeout
                                     : deadline;
        const auto read_deadline = sink != nullptr ? min(expires, steady_clock::now() + milliseconds(50)) : expires;
        bool made_progress = false;
        try {
            made_progress = pump_once(read_deadline);
        } catch (const exception&) {
            if (goaway_received_ && !fatal_error_) {
                // The peer announced GOAWAY and then closed; streams at or below last_stream_id keep their result.
                const bool retryable = is_retryable_goaway(goaway_error_);
                fail_all_remaining(retryable ? http2_failure_kind::goaway_retryable : http2_failure_kind::goaway_fatal,
                                   goaway_error_, retryable, "connection closed after GOAWAY");
                connection_failed_ = true;
                connected_ = false;
                try {
                    client_.disconnect();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // ignore
                }
                return;
            }
            throw;
        }

        const auto now = steady_clock::now();
        const auto observed_expiry = sink != nullptr && sink->progress_ != steady_clock::time_point{}
                                             ? sink->progress_ + idle_timeout
                                             : deadline;
        if (finalized_ < batch_results_.size() &&
            (sink != nullptr ? now >= observed_expiry : !made_progress && now >= expires)) {
            if (sink != nullptr && !streams_.empty()) {
                const auto stream_id = streams_.begin()->first;
                send_rst_stream(stream_id, http2_error::cancel);
                fail_stream(stream_id, http2_failure_kind::timeout, http2_error::cancel, false,
                            "HTTP/2 response idle timeout");
                flush_output();
                return;
            }
            mark_timeout_failures();
            connection_failed_ = true;
            connected_ = false;
            try {
                client_.disconnect();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
            return;
        }
    }
}

vector<http2_client_response> http2_client::request_many(const vector<http_client_request>& requests,
                                                         const milliseconds timeout) {
    return request_batch(requests, timeout, nullptr);
}

vector<http2_client_response> http2_client::request_batch(const vector<http_client_request>& requests,
                                                          const milliseconds timeout, response_sink* sink) {
    // TODO: P2 replace the serial blocking request_batch/pump loop with a true asynchronous multiplexed I/O loop
    // (dedicated reader/writer or reactor); competing callers currently only wait with a bounded timeout.
    // The connection still serializes blocking exchanges,
    // but waiting for another request must respect the caller's deadline instead of blocking forever.
    const milliseconds wait_limit =
            timeout > milliseconds(0)
                    ? timeout
                    : (config_.receive_timeout > milliseconds(0) ? config_.receive_timeout : milliseconds(5000));
    const auto wait_deadline = steady_clock::now() + wait_limit;
    unique_lock<recursive_mutex> lk(mutex_, lock_quiet);
    while (!lk.owns_lock()) {
        if (steady_clock::now() >= wait_deadline) {
            NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
        }
        this_thread::sleep_for_ms(1);
        static_cast<void>(lk.try_lock());
    }
    // Another batch may have released the connection lock while running a user callback; wait for it to finish.
    while (batch_active_) {
        if (steady_clock::now() >= wait_deadline) {
            NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with another request"));
        }
        lk.unlock_quiet();
        this_thread::sleep_for_ms(1);
        lk.lock_quiet();
    }

    struct batch_guard {
        bool& flag;
        explicit batch_guard(bool& value) :
        flag(value) {
            flag = true;
        }
        ~batch_guard() { flag = false; }
    } batch_guard(batch_active_);

    if (streaming_stream_id_ != 0) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 client is busy with a streaming request"));
    }
    if (requests.empty()) {
        return {};
    }
    if (sink != nullptr && requests.size() != 1) {
        NEFORCE_THROW_EXCEPTION(value_exception("HTTP/2 response observer requires a single request"));
    }

    const string scheme = requests[0].scheme.empty() ? string("http") : requests[0].scheme.lowercase();
    if (scheme != "http" && scheme != "https") {
        NEFORCE_THROW_EXCEPTION(http_exception("Unsupported scheme for HTTP/2: " + scheme));
    }
    const bool use_tls = scheme == "https";
    if (!use_tls && !config_.h2c_upgrade) {
        NEFORCE_THROW_EXCEPTION(
                http_exception("HTTP/2 cleartext prior knowledge is not supported; NexusForce servers only accept "
                               "the HTTP/1.1 Upgrade: h2c handshake"));
    }
    for (const auto& req: requests) {
        if (req.host.empty()) {
            NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 request host is empty"));
        }
        if (!static_cast<bool>(req.port)) {
            NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 request port is undefined"));
        }
        const string req_scheme = req.scheme.empty() ? string("http") : req.scheme.lowercase();
        if (req_scheme != scheme || req.host != requests[0].host || !(req.port == requests[0].port)) {
            NEFORCE_THROW_EXCEPTION(http_exception("request_many requires all requests to share one origin"));
        }
    }

    last_failure_kind_ = http2_failure_kind::none;
    last_failure_error_ = http2_error::no_error;
    last_failure_stream_id_ = 0;

    milliseconds limit = timeout;
    if (limit <= milliseconds(0)) {
        limit = config_.receive_timeout > milliseconds(0) ? config_.receive_timeout : milliseconds(5000);
    }
    const steady_clock::time_point deadline = steady_clock::now() + limit;

    try {
        if (!connection_matches(requests[0].host, requests[0].port, use_tls)) {
            close();
            open_transport(requests[0].host, requests[0].port, use_tls);
        }
    } catch (...) {
        connection_failed_ = true;
        try {
            close();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        throw;
    }

    batch_results_.assign(requests.size(), http2_client_response{});
    for (auto& result: batch_results_) {
        result.ok = false;
    }
    finalized_ = 0;
    batch_body_bytes_ = byte_size{};
    pending_.clear();
    pending_head_ = 0;

    try {
        if (sink != nullptr && sink->cancelled_()) {
            batch_results_.front().error_message = "Aborted";
            batch_results_.front().stream_completion = http_stream_completion::cancelled;
            finalized_ = batch_results_.size();
        } else if (!use_tls && h2c_upgrade_pending_) {
            h2c_upgrade_pending_ = false;
            begin_h2c_upgrade(requests[0], scheme, deadline, sink);
            for (size_t i = 1; i < requests.size(); ++i) {
                pending_request entry;
                entry.request = requests[i];
                entry.scheme = scheme;
                entry.result_index = i;
                pending_.push_back(move(entry));
            }
        } else {
            for (size_t i = 0; i < requests.size(); ++i) {
                pending_request entry;
                entry.request = requests[i];
                entry.scheme = scheme;
                entry.result_index = i;
                pending_.push_back(move(entry));
            }
        }
        if (finalized_ < batch_results_.size()) {
            run_batch(deadline, limit, sink);
        }
    } catch (...) {
        connection_failed_ = true;
        try {
            close();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        throw;
    }

    if (sink != nullptr) {
        auto& result = batch_results_.front();
        if (result.stream_completion == http_stream_completion::not_streaming) {
            result.stream_completion =
                    result.ok ? http_stream_completion::complete
                              : (result.failure == http2_failure_kind::timeout ? http_stream_completion::timed_out
                                                                               : http_stream_completion::failed);
        }
    }
    vector<http2_client_response> results = move(batch_results_);
    batch_results_.clear();
    pending_.clear();
    pending_head_ = 0;
    finalized_ = 0;
    return results;
}

http2_client_response http2_client::request(const http_client_request& req, const milliseconds timeout) {

    vector<http_client_request> requests;
    requests.push_back(req);

    vector<http2_client_response> results;
    try {
        results = request_many(requests, timeout);
    } catch (...) {
        try {
            close();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        throw;
    }
    if (results.size() != 1U) {
        try {
            close();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 batch result mismatch"));
    }

    http2_client_response response = move(results[0]);
    if (response.ok) {
        return response;
    }

    const http2_error goaway_code = goaway_received_ ? goaway_error_ : http2_error::no_error;
    raise_failure(response, goaway_code);
}

void http2_client::raise_failure(const http2_client_response& response, const http2_error goaway_code) {
    const http2_failure_kind failure = response.failure;
    const http2_error stream_error = response.stream_error;
    const string message = response.error_message;
    const uint32_t stream_id = response.stream_id;
    try {
        close();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }

    last_failure_kind_ = failure;
    last_failure_stream_id_ = stream_id;
    last_failure_error_ = stream_error;

    if (failure == http2_failure_kind::goaway_retryable || failure == http2_failure_kind::goaway_fatal) {
        last_failure_error_ = goaway_code;
        NEFORCE_THROW_EXCEPTION(
                http_exception(string("HTTP/2 connection closed by GOAWAY: ") + string(http2_error_name(goaway_code))));
    }
    if (failure == http2_failure_kind::timeout) {
        last_failure_error_ = http2_error::no_error;
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 request timed out"));
    }
    if (failure == http2_failure_kind::stream_reset) {
        string text = "HTTP/2 stream reset: ";
        text += string(http2_error_name(stream_error));
        if (!message.empty()) {
            text += " (";
            text += message;
            text += ")";
        }
        NEFORCE_THROW_EXCEPTION(http_exception(text));
    }
    NEFORCE_THROW_EXCEPTION(http_exception(message.empty() ? string("HTTP/2 request failed") : message));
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

http2_client_stream::http2_client_stream(http2_client& client, http_client_request request) :
client_(&client),
request_(move(request)) {
    if (!request_.body.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("HTTP/2 streaming request body must be sent with send_data()"));
    }
}

http2_client_stream::~http2_client_stream() {
    if (client_ != nullptr && started_ && !finished_) {
        try {
            client_->stream_reset(*this, http2_error::cancel);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    }
}

void http2_client_stream::start(const milliseconds timeout) {
    if (client_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request has no client"));
    }
    if (started_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request already started"));
    }
    client_->stream_begin(*this, client_->stream_deadline(timeout));
}

void http2_client_stream::send_data(const string_view data, const milliseconds timeout) {
    if (!started_ || ended_ || finished_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request is not writable"));
    }
    client_->stream_write(*this, data, client_->stream_deadline(timeout));
}

void http2_client_stream::end_stream(const milliseconds timeout) {
    if (!started_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request is not started"));
    }
    if (ended_ || finished_) {
        return;
    }
    client_->stream_end(*this, client_->stream_deadline(timeout));
}

http2_client_response http2_client_stream::read_response(const milliseconds timeout) {
    if (!started_) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 streaming request is not started"));
    }
    if (finished_) {
        return response_;
    }
    if (!ended_) {
        NEFORCE_THROW_EXCEPTION(http_exception("end_stream() must be called before read_response()"));
    }
    response_ = client_->stream_read(*this, client_->stream_deadline(timeout));
    return response_;
}

void http2_client_stream::reset(const http2_error code) {
    if (client_ == nullptr || !started_ || finished_) {
        finished_ = true;
        return;
    }
    client_->stream_reset(*this, code);
}

uint32_t http2_client_stream::stream_id() const noexcept { return stream_id_; }

bool http2_client_stream::started() const noexcept { return started_; }

bool http2_client_stream::request_finished() const noexcept { return ended_; }

bool http2_client_stream::response_finished() const noexcept { return finished_; }

const http2_client_response& http2_client_stream::response() const noexcept { return response_; }

void http2_client::connection_error(const http2_error code, const string_view debug_data) {
    fatal_error_ = true;
    connection_failed_ = true;
    last_failure_kind_ = http2_failure_kind::protocol_error;
    last_failure_error_ = code;
    last_failure_stream_id_ = 0;
    try {
        if (client_.is_connected() && preface_sent_) {
            http2_goaway_frame goaway;
            goaway.last_stream_id = 0;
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

void http2_client::throw_timeout() const { NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 request timed out")); }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
