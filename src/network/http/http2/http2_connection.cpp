#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include "../request_normalization.hpp"
#include "../request_observation.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    bool is_server_stream(const uint32_t stream_id) noexcept { return stream_id != 0 && (stream_id & 1U) == 0; }

    vector<hpack_header_field> response_headers_to_hpack(uint16_t status_code,
                                                         const flat_unordered_map<string, string>& headers) {
        vector<hpack_header_field> result;
        result.push_back({":status", to_string(status_code)});

        for (const auto& h: headers) {
            const string lower = h.first.lowercase();
            if (lower == "connection" || lower == "transfer-encoding" || lower == "keep-alive" ||
                lower == "proxy-connection" || lower == "upgrade" || lower.starts_with(":")) {
                continue;
            }
            result.push_back({lower, h.second});
        }
        return result;
    }

    vector<hpack_header_field> response_trailers_to_hpack(const flat_unordered_map<string, string>& trailers) {
        vector<hpack_header_field> result;
        for (const auto& t: trailers) {
            const string lower = t.first.lowercase();
            if (lower.empty() || lower.starts_with(":") || lower == "connection" || lower == "transfer-encoding" ||
                lower == "keep-alive" || lower == "proxy-connection" || lower == "upgrade") {
                continue;
            }
            result.push_back({lower, t.second});
        }
        return result;
    }

    bool is_lowercase_header_name(const string& name) {
        for (const char c: name) {
            if (c >= 'A' && c <= 'Z') {
                return false;
            }
        }
        return true;
    }

    bool is_forbidden_connection_header(const string& name) {
        return name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
               name == "transfer-encoding" || name == "upgrade";
    }

    vector<hpack_header_field> push_fields_from_headers(const flat_unordered_map<string, string>& headers) {
        vector<hpack_header_field> result;
        result.reserve(headers.size());
        for (const auto& header: headers) {
            const string lower = header.first.lowercase();
            if (lower.empty() || lower.starts_with(":") || is_forbidden_connection_header(lower)) {
                continue;
            }
            result.push_back({lower, header.second});
        }
        return result;
    }
} // namespace


http2_connection::http2_connection(unique_ptr<tcp_socket> socket, reactor& ctx) :
socket_(move(socket)),
ctx_(&ctx),
encoder_(remote_settings_.header_table_size()),
decoder_(local_settings_.header_table_size()),
send_flow_control_(http2_default_initial_window_size),
receive_flow_control_(http2_default_initial_window_size) {
    framer_.set_max_frame_size(local_settings_.max_frame_size());
    // RFC 7540 §6.5.2: SETTINGS_ENABLE_PUSH defaults to 1,
    // even though the generic settings object keeps 0 for its own server-side defaults.
    remote_settings_.set(http2_settings_id::enable_push, 1);
}

http2_connection::http2_connection(reactor& ctx) :
http2_connection(nullptr, ctx) {}

http2_connection::~http2_connection() {
    try {
        close_connection();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
}

byte_size http2_connection::remote_frame_size() const noexcept {
    const byte_size size = remote_settings_.max_frame_size();
    if (size < http2_min_max_frame_size || size > http2_max_max_frame_size) {
        return http2_max_frame_size;
    }
    return size;
}

void http2_connection::start() {
    lock<recursive_mutex> lk(stream_mutex_);
    if (started_ || closed_) {
        return;
    }
    started_ = true;

    framer_.set_max_frame_size(local_settings_.max_frame_size());
    send_flow_control_.set_initial_window(remote_settings_.initial_window_size());
    receive_flow_control_.set_initial_window(local_settings_.initial_window_size());

    // RFC 7540 §3.5: the server connection preface is the SETTINGS frame sent from local settings.
    byte_size max_frame_size = local_settings_.max_frame_size();
    if (max_frame_size < http2_min_max_frame_size || max_frame_size > http2_max_max_frame_size) {
        max_frame_size = http2_max_frame_size;
    }
    http2_settings_frame settings;
    settings.entries.push_back(
            {http2_settings_id::header_table_size, static_cast<uint32_t>(local_settings_.header_table_size().bytes())});
    settings.entries.push_back({http2_settings_id::max_concurrent_streams, local_settings_.max_concurrent_streams()});
    settings.entries.push_back({http2_settings_id::initial_window_size,
                                static_cast<uint32_t>(local_settings_.initial_window_size().bytes())});
    settings.entries.push_back({http2_settings_id::max_frame_size, static_cast<uint32_t>(max_frame_size.bytes())});
    settings.entries.push_back({http2_settings_id::max_header_list_size, local_settings_.max_header_list_size()});

    write_frame(http2_framer::encode_settings_frame(settings));
    flush_writes();

    if (!closed_ && socket_ != nullptr && ctx_ != nullptr) {
        auto weak_self = weak_from_this();
        ctx_->add_fd(
                socket_->native_handle(), epoll_event::in,
                [weak_self](native_socket_type fd, epoll_event events, error_code ec) {
                    if (const auto self = weak_self.lock()) {
                        self->on_readable(fd, events, ec);
                    }
                },
                false);
        io_registered_ = true;
    }

    // TLS streams are driven by their owning reactor thread only: OpenSSL read/write on the same
    // stream must stay single-threaded, so TLS connections keep synchronous writes.
    if (!closed_ && socket_ != nullptr && ctx_ != nullptr && dynamic_cast<ssl_socket*>(socket_.get()) == nullptr) {
        lock<mutex> lk2(write_mutex_);
        if (!writer_running_) {
            writer_stop_ = false;
            writer_busy_ = false;
            writer_running_ = true;
            writer_thread_ = thread([this] { writer_loop(); });
        }
    }
}

void http2_connection::set_output_sink(output_sink sink) {
    lock<recursive_mutex> lk(stream_mutex_);
    output_sink_ = move(sink);
    flush_writes();
}

void http2_connection::on_readable(native_socket_type /*fd*/, epoll_event /*events*/, error_code /*ec*/) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    byte_t buffer[16384]; // 16 KB
    ssize_t received = 0;
    try {
        lock<mutex> io_lk(io_mutex_);
        const memory_view<char> bytes(reinterpret_cast<char*>(buffer), sizeof(buffer));
        if (const auto* ssl = dynamic_cast<ssl_socket*>(socket_.get())) {
            received = socket_->receive(bytes);
            if (received == 0 && ssl->read_would_block()) {
                return;
            }
        } else {
            const auto result = socket_->receive_with_status(bytes);
            if (!result) {
                return;
            }
            received = *result;
        }
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
        close_connection(http2_error::internal_error);
        return;
    }
    if (received <= 0) {
        close_connection(received == 0 ? http2_error::no_error : http2_error::internal_error);
        return;
    }
    process_input(buffer, static_cast<size_t>(received));
}

void http2_connection::on_writable(native_socket_type /*fd*/, epoll_event /*events*/, error_code /*ec*/) {
    lock<recursive_mutex> lk(stream_mutex_);
    flush_writes();
}

void http2_connection::process_input(const byte_t* data, size_t len) {
    constexpr size_t MAX_READ_BUFFER_SIZE = 65536; // 64 KB

    unique_lock<recursive_mutex> lk(stream_mutex_, lock_quiet);
    if (closed_ || data == nullptr || len == 0) {
        return;
    }

    if (read_buffer_.size() + len > MAX_READ_BUFFER_SIZE) {
        connection_error(http2_error::enhance_your_calm, "read buffer overflow");
        return;
    }
    read_buffer_.insert(read_buffer_.end(), data, data + len);

    if (!preface_received_) {
        if (read_buffer_.size() < http2_client_preface.size()) {
            return;
        }
        const string_view received(reinterpret_cast<const char*>(read_buffer_.data()), http2_client_preface.size());
        if (received != http2_client_preface) {
            connection_error(http2_error::protocol_error, "invalid client connection preface");
            return;
        }
        preface_received_ = true;
        read_buffer_.erase(read_buffer_.begin(),
                           read_buffer_.begin() + static_cast<ptrdiff_t>(http2_client_preface.size()));
    }

    if (read_buffer_.empty()) {
        return;
    }

    framer_.decode_frames(read_buffer_.data(), read_buffer_.size(),
                          [this](http2_frame_type type, http2_flag flags, uint32_t stream_id, const byte_t* payload,
                                 size_t frame_len) { handle_frame(type, flags, stream_id, payload, frame_len); });
    read_buffer_.clear();

    if (framer_.has_error()) {
        connection_error(framer_.error(), "frame validation failure");
        return;
    }
    if (closed_) {
        return;
    }
    if (preface_received_ && initial_settings_received_ && client_preface_handler_) {
        auto handler = move(client_preface_handler_);
        // Run application preface work outside the connection lock: the h2c upgrade handler sends the
        // first response and may join the plaintext writer thread; holding stream_mutex_ here stalls
        // or deadlocks with concurrent frame processing and connection teardown.
        lk.unlock_quiet();
        handler();
        lk.lock_quiet();
        if (closed_) {
            return;
        }
    }
    flush_writes();
    maybe_close_after_goaway();
}

void http2_connection::handle_frame(http2_frame_type type, http2_flag flags, uint32_t stream_id, const byte_t* payload,
                                    size_t len) {
    if (closed_) {
        return;
    }
    if (!initial_settings_received_) {
        if (type != http2_frame_type::settings || (flags & http2_flag::ack) != http2_flag::none) {
            connection_error(http2_error::protocol_error, "client connection preface is not followed by SETTINGS");
            return;
        }
        initial_settings_received_ = true;
    }
    if (closed_) {
        return;
    }

    // RFC 7540 §6.10: a header block must be carried by contiguous HEADERS/PUSH_PROMISE + CONTINUATION frames.
    if (continuation_stream_id_ != 0) {
        if (type != http2_frame_type::continuation || stream_id != continuation_stream_id_) {
            connection_error(http2_error::protocol_error, "interleaved frame inside header block");
            return;
        }
    } else if (type == http2_frame_type::continuation) {
        connection_error(http2_error::protocol_error, "unexpected CONTINUATION");
        return;
    }

    // RFC 7540 §3.5: the first frame from the peer must be a non-ACK SETTINGS frame.
    if (awaiting_peer_settings_) {
        if (type != http2_frame_type::settings || (flags & http2_flag::ack) != http2_flag::none) {
            connection_error(http2_error::protocol_error, "first peer frame is not SETTINGS");
            return;
        }
        awaiting_peer_settings_ = false;
    }

    if (peer_goaway_received_ && is_server_stream(stream_id) && stream_id > peer_last_stream_id_) {
        // The peer declared it will not process these streams; discard their frames.
        return;
    }

    switch (type) {
        case http2_frame_type::data:
            handle_data_frame(flags, stream_id, payload, len);
            break;
        case http2_frame_type::headers:
            handle_headers_frame(flags, stream_id, payload, len);
            break;
        case http2_frame_type::settings:
            handle_settings_frame(flags, payload, len);
            break;
        case http2_frame_type::ping:
            handle_ping_frame(flags, payload, len);
            break;
        case http2_frame_type::goaway:
            handle_goaway_frame(payload, len);
            break;
        case http2_frame_type::rst_stream:
            handle_rst_stream_frame(stream_id, payload, len);
            break;
        case http2_frame_type::window_update:
            handle_window_update_frame(stream_id, payload, len);
            break;
        case http2_frame_type::priority:
            handle_priority_frame(stream_id, payload, len);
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

void http2_connection::handle_data_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len) {
    const bool end_stream = (flags & http2_flag::end_stream) != http2_flag::none;

    byte_vector data;
    uint8_t pad_length = 0;
    auto parse_error = http2_error::no_error;
    if (!http2_framer::parse_data_payload(flags, payload, len, data, pad_length, parse_error)) {
        connection_error(parse_error, "invalid DATA padding");
        return;
    }

    const auto stream_it = streams_.find(stream_id);
    if (stream_it == streams_.end() || !stream_it->second->can_receive()) {
        if (stream_id > last_stream_id_) {
            connection_error(http2_error::protocol_error, "DATA on idle stream");
        } else {
            send_rst_stream(stream_id, http2_error::stream_closed);
        }
        return;
    }

    // RFC 7540 §6.9.1: the whole payload (including padding) is flow-controlled.
    const byte_size flow_length(min<size_t>(len, http2_max_window_size.bytes()));
    if (!receive_flow_control_.can_send(stream_id, flow_length) ||
        !receive_flow_control_.consume(stream_id, flow_length)) {
        connection_error(http2_error::flow_control_error, "DATA exceeded receive window");
        return;
    }
    if (closed_) {
        return;
    }

    const auto pending_it = pending_.find(stream_id);
    if (pending_it == pending_.end()) {
        withheld_credit_[stream_id] += flow_length.bytes();
        send_rst_stream(stream_id, http2_error::stream_closed);
        return;
    }

    auto& request = pending_it->second;
    const bool buffer_body = !data_handler_ || data_handler_buffers_;
    // Receive credit is returned only while the buffered body stays within the per-stream and
    // per-connection budgets; otherwise the receive window shrinks and backpressures the peer.
    const bool can_retain = !buffer_body || (data.size() <= max_request_body_size_ - request.data.size() &&
                                             data.size() <= max_total_buffered_body_size_ - buffered_body_bytes_);
    const bool grant_window = flow_length.is_zero() || can_retain;
    if ((request.has_content_length && data.size() > request.content_length - request.received_body_bytes_) ||
        (end_stream && request.has_content_length &&
         request.received_body_bytes_ + data.size() != request.content_length)) {
        withheld_credit_[stream_id] += flow_length.bytes();
        send_rst_stream(stream_id, http2_error::protocol_error);
        return;
    }
    if (buffer_body && !can_retain) {
        withheld_credit_[stream_id] += flow_length.bytes();
        send_rst_stream(stream_id, http2_error::enhance_your_calm);
        return;
    }
    if (grant_window) {
        if (!flow_length.is_zero() && buffer_body) {
            send_window_update(0, flow_length);
            send_window_update(stream_id, flow_length);
        }
        // Streaming consumers return credit only after their callback consumed the chunk.
    } else {
        withheld_credit_[stream_id] += flow_length.bytes();
    }
    request.received_body_bytes_ += data.size();

    if (data_handler_) {
        // Streaming consumers observe every DATA chunk in arrival order and may finish the stream from the callback.
        data_handler_(stream_id, data.empty() ? nullptr : data.data(), data.size(), end_stream);
        if (closed_) {
            return;
        }
    }

    const auto buffered_it = pending_.find(stream_id);
    if (buffered_it == pending_.end()) {
        // The data handler may have reset the stream; there is nothing left to buffer or dispatch.
        if (!buffer_body && !flow_length.is_zero()) {
            send_window_update(0, flow_length);
        }
        return;
    }
    if (!buffer_body && !flow_length.is_zero()) {
        send_window_update(0, flow_length);
        send_window_update(stream_id, flow_length);
    }
    if (buffer_body) {
        buffered_it->second.data.insert(buffered_it->second.data.end(), data);
        buffered_body_bytes_ += data.size();
    }

    if (end_stream) {
        const auto current_stream = streams_.find(stream_id);
        if (current_stream != streams_.end()) {
            current_stream->second->on_receive_data(true);
        }
        buffered_it->second.end_stream = true;
        dispatch_request(stream_id);
    }
}

void http2_connection::handle_headers_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len) {
    const bool end_stream = (flags & http2_flag::end_stream) != http2_flag::none;
    const bool end_headers = (flags & http2_flag::end_headers) != http2_flag::none;

    http2_headers_payload parsed;
    auto parse_error = http2_error::no_error;
    if (!http2_framer::parse_headers_payload(flags, payload, len, parsed, parse_error)) {
        connection_error(parse_error, "invalid HEADERS payload");
        return;
    }
    if (parsed.has_priority && parsed.priority.stream_dependency == stream_id) {
        send_rst_stream(stream_id, http2_error::protocol_error);
        return;
    }
    const http2_priority stream_priority = parsed.has_priority ? parsed.priority : http2_priority{0, 15, false};

    const auto stream_it = streams_.find(stream_id);
    if (stream_it == streams_.end()) {
        // RFC 7540 §5.1.1: client-initiated streams use odd, monotonically increasing identifiers.
        if ((stream_id & 1U) == 0) {
            connection_error(http2_error::protocol_error, "even client stream id");
            return;
        }
        if (stream_id <= last_stream_id_) {
            connection_error(http2_error::protocol_error, "non-monotonic stream id");
            return;
        }
        last_stream_id_ = stream_id;

        pending_stream ps;
        const uint32_t limit = local_settings_.max_concurrent_streams();
        ps.refused = draining_ || streams_.size() >= limit;
        ps.end_stream = end_stream;

        streams_[stream_id] = make_unique<http2_stream>(stream_id);
        pending_[stream_id] = move(ps);
        if (!pending_[stream_id].refused && (parsed.has_priority || !priority_tree_.contains(stream_id))) {
            if (priority_update_exceeds_limit(stream_id, stream_priority)) {
                connection_error(http2_error::enhance_your_calm, "too many priority nodes");
                return;
            }
            priority_tree_.update(stream_id, stream_priority);
        }
    } else {
        const auto pending_it = pending_.find(stream_id);
        if (pending_it == pending_.end() || !pending_it->second.headers_received) {
            connection_error(http2_error::protocol_error, "unexpected HEADERS");
            return;
        }
        // A second HEADERS on the same stream carries trailers and must end the stream.
        if (!end_stream) {
            connection_error(http2_error::protocol_error, "trailing HEADERS without END_STREAM");
            return;
        }
        if (parsed.has_priority) {
            if (priority_update_exceeds_limit(stream_id, stream_priority)) {
                connection_error(http2_error::enhance_your_calm, "too many priority nodes");
                return;
            }
            priority_tree_.update(stream_id, stream_priority);
        }
    }

    auto& ps = pending_[stream_id];
    if (ps.headers_received) {
        ps.end_stream = true;
    } else {
        ps.end_stream = end_stream;
    }
    ps.header_block_fragment.insert(ps.header_block_fragment.end(), parsed.header_block.begin(),
                                    parsed.header_block.end());

    if (!end_headers) {
        ps.waiting_continuation = true;
        continuation_stream_id_ = stream_id;
        return;
    }
    finish_header_block(stream_id, ps.end_stream);
}

void http2_connection::finish_header_block(uint32_t stream_id, bool end_stream) {
    const auto it = pending_.find(stream_id);
    if (it == pending_.end()) {
        connection_error(http2_error::internal_error, "header block state lost");
        return;
    }
    auto& ps = it->second;
    ps.waiting_continuation = false;
    continuation_stream_id_ = 0;
    if (ps.header_block_fragment.size() > max_header_block_size_.bytes()) {
        connection_error(http2_error::enhance_your_calm, "request header block exceeds limit");
        return;
    }

    vector<hpack_header_field> fields;
    auto hpack_decode_error = hpack_error::none;
    if (!decoder_.decode(ps.header_block_fragment.data(), ps.header_block_fragment.size(), fields,
                         hpack_decode_error)) {
        connection_error(http2_error::compression_error, "HPACK decoding failed");
        return;
    }
    ps.header_block_fragment.clear();

    if (ps.refused) {
        send_rst_stream(stream_id, http2_error::refused_stream);
        return;
    }

    if (!ps.headers_received) {
        uint64_t list_size = 0;
        for (const auto& field: fields) {
            list_size += static_cast<uint64_t>(field.name.size()) + field.value.size() + 32;
        }
        if (list_size > local_settings_.max_header_list_size()) {
            send_oversized_headers(stream_id);
            return;
        }

        http2_request_head_info info;
        const http2_header_validation validation = http2_validate_request_headers(fields, info);
        if (validation != http2_header_validation::ok) {
            if (validation == http2_header_validation::uppercase_header_name) {
                // RFC 7540 §8.1.2.1: an uppercase field name is a connection error.
                connection_error(http2_error::protocol_error, "uppercase request header name");
            } else {
                // RFC 7540 §8.1.2.6: other malformed requests are stream errors.
                send_rst_stream(stream_id, http2_error::protocol_error);
            }
            return;
        }

        ps.headers_received = true;
        ps.has_content_length = info.has_content_length;
        ps.content_length = info.content_length;
        remember_request_meta(stream_id, fields);
        ps.headers = move(fields);

        const auto stream_it = streams_.find(stream_id);
        if (stream_it != streams_.end()) {
            stream_it->second->on_receive_headers(end_stream);
        }
        if (end_stream) {
            dispatch_request(stream_id);
        }
        return;
    }

    // Trailers must not contain pseudo headers and all names must be lowercase.
    for (const auto& field: fields) {
        if (field.name.empty() || field.name.starts_with(":") || !is_lowercase_header_name(field.name) ||
            is_forbidden_connection_header(field.name)) {
            connection_error(http2_error::protocol_error, "invalid trailer fields");
            return;
        }
    }
    ps.trailers = move(fields);

    const auto stream_it = streams_.find(stream_id);
    if (stream_it != streams_.end()) {
        stream_it->second->on_receive_headers(true);
    }
    dispatch_request(stream_id);
}

void http2_connection::handle_continuation_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload,
                                                 size_t len) {
    const auto it = pending_.find(stream_id);
    if (it == pending_.end() || !it->second.waiting_continuation) {
        connection_error(http2_error::protocol_error, "CONTINUATION without HEADERS");
        return;
    }

    it->second.header_block_fragment.insert(it->second.header_block_fragment.end(), payload, payload + len);
    if ((flags & http2_flag::end_headers) != http2_flag::none) {
        const bool end_stream = it->second.end_stream;
        finish_header_block(stream_id, end_stream);
    }
}

bool http2_connection::priority_update_exceeds_limit(const uint32_t stream_id,
                                                     const http2_priority& priority) const noexcept {
    size_t additions = 0;
    if (!priority_tree_.contains(stream_id)) {
        ++additions;
    }
    if (priority.stream_dependency != 0 && priority.stream_dependency != stream_id &&
        !priority_tree_.contains(priority.stream_dependency)) {
        ++additions;
    }
    return priority_tree_.size() + additions > max_priority_nodes_.bytes();
}

void http2_connection::handle_priority_frame(uint32_t stream_id, const byte_t* payload, size_t len) {
    // RFC 7540 §6.3: PRIORITY is never valid on the connection stream.
    if (stream_id == 0) {
        connection_error(http2_error::protocol_error, "PRIORITY on stream 0");
        return;
    }
    // RFC 7540 §6.3: a length other than 5 octets is a stream error of type FRAME_SIZE_ERROR.
    if (len != 5) {
        send_rst_stream(stream_id, http2_error::frame_size_error);
        return;
    }
    byte_reader cur(payload, len);
    auto dependency_opt = cur.read_be32();
    auto weight_opt = cur.read_u8();
    if (!dependency_opt || !weight_opt) {
        return;
    }
    const uint32_t dependency = *dependency_opt & 0x7FFFFFFF;
    if (dependency == stream_id) {
        send_rst_stream(stream_id, http2_error::protocol_error);
        return;
    }
    http2_priority priority;
    priority.stream_dependency = dependency;
    priority.weight = *weight_opt;
    priority.exclusive = (*dependency_opt & 0x80000000) != 0;
    if (priority_update_exceeds_limit(stream_id, priority)) {
        connection_error(http2_error::enhance_your_calm, "too many priority nodes");
        return;
    }
    priority_tree_.update(stream_id, priority);
}

void http2_connection::handle_push_promise_frame(uint32_t /*stream_id*/, const byte_t* /*payload*/, size_t /*len*/) {
    // RFC 7540 §6.6: a server that receives PUSH_PROMISE must treat it as a connection error.
    connection_error(http2_error::protocol_error, "server received PUSH_PROMISE");
}

void http2_connection::handle_settings_frame(http2_flag flags, const byte_t* payload, size_t len) {
    if ((flags & http2_flag::ack) != http2_flag::none) {
        return;
    }
    if (len % 6 != 0) {
        connection_error(http2_error::frame_size_error, "SETTINGS length is not a multiple of 6");
        return;
    }

    byte_reader cur(payload, len);
    http2_settings_frame settings;
    while (cur.remaining() >= 6) {
        auto id_opt = cur.read_be16();
        auto value_opt = cur.read_be32();
        if (!id_opt || !value_opt) {
            break;
        }
        settings.entries.push_back({static_cast<http2_settings_id>(*id_opt), *value_opt});
    }

    const http2_error validation = http2_validate_settings(settings.entries);
    if (validation != http2_error::no_error) {
        connection_error(validation, "invalid SETTINGS value");
        return;
    }

    remote_settings_.apply_remote_settings(settings);

    // The peer's SETTINGS_HEADER_TABLE_SIZE limits our encoder only.
    encoder_.set_max_table_size(remote_settings_.header_table_size());

    // RFC 7540 §6.9.2: adjust every existing stream window by the delta.
    if (!send_flow_control_.set_initial_window(remote_settings_.initial_window_size())) {
        connection_error(http2_error::flow_control_error, "SETTINGS_INITIAL_WINDOW_SIZE overflow");
        return;
    }

    http2_settings_frame ack;
    ack.ack = true;
    write_frame(http2_framer::encode_settings_frame(ack));

    flush_pending_output();
}

void http2_connection::handle_ping_frame(http2_flag flags, const byte_t* payload, size_t len) {
    if ((flags & http2_flag::ack) != http2_flag::none) {
        return;
    }
    if (len != 8) {
        connection_error(http2_error::frame_size_error, "PING length is not 8");
        return;
    }
    byte_reader cur(payload, len);
    auto data_opt = cur.read_be64();
    if (!data_opt) {
        return;
    }
    http2_ping_frame ping;
    ping.ack = true;
    ping.opaque_data = *data_opt;
    write_frame(http2_framer::encode_ping_frame(ping));
}

void http2_connection::handle_goaway_frame(const byte_t* payload, size_t len) {
    if (len < 8) {
        connection_error(http2_error::frame_size_error, "GOAWAY length is less than 8");
        return;
    }
    byte_reader cur(payload, len);
    auto stream_opt = cur.read_be32();
    const auto code_opt = cur.read_be32();
    if (!stream_opt || !code_opt) {
        return;
    }

    peer_goaway_received_ = true;
    peer_goaway_closes_connection_ = !streams_.empty() || !pending_.empty() || !outbound_.empty();
    const uint32_t last_stream_id = *stream_opt & 0x7FFFFFFF;
    peer_last_stream_id_ = min(last_stream_id, peer_last_stream_id_);

    // A client's GOAWAY limits only streams initiated by this server.
    vector<uint32_t> dropped;
    for (const auto& entry: streams_) {
        if (is_server_stream(entry.first) && entry.first > peer_last_stream_id_) {
            dropped.push_back(entry.first);
        }
    }
    for (const uint32_t id: dropped) {
        streams_.erase(id);
        erase_pending(id);
        release_withheld_credit(id, false);
        outbound_.erase(id);
        request_meta_.erase(id);
        priority_tree_.remove(id);
    }
}

void http2_connection::handle_rst_stream_frame(uint32_t stream_id, const byte_t* /*payload*/, size_t len) {
    if (len != 4) {
        connection_error(http2_error::frame_size_error, "RST_STREAM length is not 4");
        return;
    }
    if (!streams_.contains(stream_id) && stream_id > last_stream_id_) {
        connection_error(http2_error::protocol_error, "RST_STREAM on idle stream");
        return;
    }
    // CVE-2023-44487 / RFC 9113 rapid-reset mitigation: bound resets per connection.
    if (++reset_stream_count_ > 1000) {
        connection_error(http2_error::enhance_your_calm, "too many stream resets");
        return;
    }
    streams_.erase(stream_id);
    erase_pending(stream_id);
    release_withheld_credit(stream_id, false);
    outbound_.erase(stream_id);
    request_meta_.erase(stream_id);
    priority_tree_.remove(stream_id);
}

void http2_connection::handle_window_update_frame(uint32_t stream_id, const byte_t* payload, size_t len) {
    if (len != 4) {
        connection_error(http2_error::frame_size_error, "WINDOW_UPDATE length is not 4");
        return;
    }
    byte_reader cur(payload, len);
    auto increment_opt = cur.read_be32();
    if (!increment_opt) {
        return;
    }
    const byte_size increment{*increment_opt & 0x7FFFFFFF};

    // RFC 7540 §6.9: a zero increment is a stream error on a stream and a connection error on stream 0.
    if (increment.is_zero()) {
        if (stream_id == 0) {
            connection_error(http2_error::protocol_error, "connection WINDOW_UPDATE with zero increment");
        } else {
            send_rst_stream(stream_id, http2_error::protocol_error);
        }
        return;
    }

    if (stream_id != 0 && !streams_.contains(stream_id)) {
        if (stream_id > last_stream_id_) {
            connection_error(http2_error::protocol_error, "WINDOW_UPDATE on idle stream");
        }
        return;
    }

    if (stream_id == 0) {
        if (!send_flow_control_.add_window(0, increment)) {
            connection_error(http2_error::flow_control_error, "connection window overflow");
            return;
        }
    } else if (!send_flow_control_.add_window(stream_id, increment)) {
        send_rst_stream(stream_id, http2_error::flow_control_error);
        return;
    }

    flush_pending_output();
}

void http2_connection::connection_error(http2_error error, string_view debug_data) {
    if (closed_) {
        return;
    }
    send_goaway(error, debug_data);
}

void http2_connection::send_window_update(uint32_t stream_id, byte_size increment) {
    increment = byte_size{increment.bytes() & 0x7FFFFFFF};
    if (increment.is_zero()) {
        return;
    }
    if (!receive_flow_control_.add_window(stream_id, increment)) {
        return;
    }
    http2_window_update_frame frame;
    frame.stream_id = stream_id;
    frame.window_size_increment = increment;
    write_frame(http2_framer::encode_window_update_frame(frame));
}

void http2_connection::send_push_promise(uint32_t stream_id, uint32_t promised_stream_id,
                                         const vector<hpack_header_field>& request_headers) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_ || draining_ || !remote_settings_.enable_push() || peer_goaway_received_) {
        return;
    }
    if (promised_stream_id == 0 || (promised_stream_id & 1U) != 0 || promised_stream_id > 0x7FFFFFFE) {
        return;
    }
    if (stream_id == 0 || (stream_id & 1U) == 0) {
        return;
    }
    const auto parent_it = streams_.find(stream_id);
    if (parent_it == streams_.end() || parent_it->second->is_closed()) {
        return;
    }
    if (streams_.contains(promised_stream_id)) {
        return;
    }

    const byte_vector header_block = encoder_.encode(request_headers);
    if (header_block.empty()) {
        return;
    }
    const byte_size max_frame = remote_frame_size();
    size_t offset = 0;
    bool first = true;

    while (offset < header_block.size()) {
        const size_t chunk_size = min<size_t>(header_block.size() - offset, max_frame.bytes());
        const bool is_last = (offset + chunk_size >= header_block.size());
        if (first) {
            http2_push_promise_frame frame;
            frame.stream_id = stream_id;
            frame.promised_stream_id = promised_stream_id;
            frame.header_block.assign(header_block.begin() + static_cast<ptrdiff_t>(offset),
                                      header_block.begin() + static_cast<ptrdiff_t>(offset + chunk_size));
            frame.end_headers = is_last;
            write_frame(http2_framer::encode_push_promise_frame(frame));
            first = false;
        } else {
            http2_continuation_frame frame;
            frame.stream_id = stream_id;
            frame.header_block.assign(header_block.begin() + static_cast<ptrdiff_t>(offset),
                                      header_block.begin() + static_cast<ptrdiff_t>(offset + chunk_size));
            frame.end_headers = is_last;
            write_frame(http2_framer::encode_continuation_frame(frame));
        }
        offset += chunk_size;
    }
    if (closed_) {
        return;
    }

    auto stream = make_unique<http2_stream>(promised_stream_id);
    stream->on_send_push_promise();
    streams_[promised_stream_id] = move(stream);
    priority_tree_.update(promised_stream_id, http2_priority{stream_id, 15, false});
    last_promised_stream_id_ = max(promised_stream_id, last_promised_stream_id_);
    if (promised_stream_id >= next_push_stream_id_) {
        next_push_stream_id_ = promised_stream_id + 2;
    }
    flush_writes();
}

vector<hpack_header_field>
http2_connection::build_push_request_headers(const uint32_t associated_stream_id, const string_view path,
                                             const vector<hpack_header_field>& extra_headers) const {
    string scheme = "https";
    string authority = "localhost";
    const auto meta_it = request_meta_.find(associated_stream_id);
    if (meta_it != request_meta_.end()) {
        if (!meta_it->second.scheme.empty()) {
            scheme = meta_it->second.scheme;
        }
        if (!meta_it->second.authority.empty()) {
            authority = meta_it->second.authority;
        }
    }

    vector<hpack_header_field> headers;
    headers.reserve(4 + extra_headers.size());
    headers.push_back({":method", "GET"});
    headers.push_back({":scheme", scheme});
    headers.push_back({":authority", authority});
    headers.push_back({":path", string(path)});
    for (const auto& header: extra_headers) {
        const string lower = header.name.lowercase();
        if (lower.empty() || lower.starts_with(":") || is_forbidden_connection_header(lower)) {
            continue;
        }
        headers.push_back({lower, header.value});
    }
    return headers;
}

bool http2_connection::push_resource(const uint32_t stream_id, const string_view path,
                                     const vector<hpack_header_field>& headers) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_ || draining_ || !remote_settings_.enable_push() || peer_goaway_received_) {
        return false;
    }
    if (stream_id == 0 || (stream_id & 1U) == 0 || path.empty() || path.front() != '/') {
        return false;
    }
    if (!streams_.contains(stream_id)) {
        return false;
    }

    const uint32_t concurrent_limit = remote_settings_.max_concurrent_streams();
    size_t pushed_streams = 0;
    for (const auto& entry: streams_) {
        if ((entry.first & 1U) == 0) {
            ++pushed_streams;
        }
    }
    if (pushed_streams >= concurrent_limit) {
        return false;
    }

    if (next_push_stream_id_ <= last_promised_stream_id_) {
        next_push_stream_id_ = last_promised_stream_id_ + 2;
    }
    if (next_push_stream_id_ == 0 || next_push_stream_id_ > 0x7FFFFFFE) {
        return false;
    }
    const uint32_t promised_stream_id = next_push_stream_id_;
    const vector<hpack_header_field> request_headers = build_push_request_headers(stream_id, path, headers);

    send_push_promise(stream_id, promised_stream_id, request_headers);
    if (closed_ || !streams_.contains(promised_stream_id)) {
        return false;
    }

    string scheme = "https";
    string authority = "localhost";
    const auto parent_meta_it = request_meta_.find(stream_id);
    if (parent_meta_it != request_meta_.end()) {
        if (!parent_meta_it->second.scheme.empty()) {
            scheme = parent_meta_it->second.scheme;
        }
        if (!parent_meta_it->second.authority.empty()) {
            authority = parent_meta_it->second.authority;
        }
    }
    auto& pushed_meta = request_meta_[promised_stream_id];
    pushed_meta.method = "GET";
    pushed_meta.scheme = scheme;
    pushed_meta.authority = authority;

    const auto weak_self = weak_from_this();
    if (router_ == nullptr) {
        vector<hpack_header_field> response_headers;
        response_headers.push_back({":status", "200"});
        send_response(promised_stream_id, response_headers, {}, true);
        return true;
    }

    const string path_string(path);
    http_request request;
    request.version = "HTTP/2";
    request.method = http_method("GET");
    const size_t query_pos = path_string.find('?');
    if (query_pos != string::npos) {
        request.path = path_string.substr(0, query_pos);
        request.query = path_string.substr(query_pos + 1);
    } else {
        request.path = path_string;
    }
    request.set_header("Host", authority);
    request.set_header("X-Forwarded-Proto", scheme);
    request.secure_transport = socket_ != nullptr && socket_->is_ssl();
    for (const auto& header: request_headers) {
        if (!header.name.starts_with(":")) {
            request.set_header(header.name.view(), header.value);
        }
    }
    request.push_callback = [weak_self, promised_stream_id](const string_view push_path,
                                                            const flat_unordered_map<string, string>& push_headers) {
        const auto self = weak_self.lock();
        if (!self) {
            return false;
        }
        return self->push_resource(promised_stream_id, push_path, push_fields_from_headers(push_headers));
    };

    dispatch_application(move(request), [weak_self, promised_stream_id](http_response response) {
        const auto self = weak_self.lock();
        if (!self || self->closed_) {
            return;
        }
        self->send_http_response(promised_stream_id, response, true);
    });
    return true;
}

bool http2_connection::push_promise(const uint32_t stream_id, const string_view path,
                                    const vector<hpack_header_field>& headers) {
    return push_resource(stream_id, path, headers);
}

void http2_connection::remember_request_meta(const uint32_t stream_id, const vector<hpack_header_field>& headers) {
    auto& meta = request_meta_[stream_id];
    for (const auto& field: headers) {
        if (field.name == ":method") {
            meta.method = field.value;
        } else if (field.name == ":scheme") {
            meta.scheme = field.value;
        } else if (field.name == ":authority") {
            meta.authority = field.value;
        }
    }
}

void http2_connection::send_response(uint32_t stream_id, const vector<hpack_header_field>& headers, string_view body,
                                     bool end_stream) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    if (peer_goaway_received_ && is_server_stream(stream_id) && stream_id > peer_last_stream_id_) {
        return;
    }
    if (!streams_.contains(stream_id)) {
        if (!draining_ && stream_id > last_stream_id_ && (stream_id & 1U) != 0) {
            // h2c upgrade: stream 1 already carries a complete HTTP/1.1 request (RFC 7540 §3.2).
            last_stream_id_ = stream_id;
            auto upgraded = make_unique<http2_stream>(stream_id);
            upgraded->on_receive_headers(true);
            streams_[stream_id] = move(upgraded);
            priority_tree_.update(stream_id, http2_priority{0, 15, false});
        } else if (stream_id != 0) {
            return;
        }
    }

    const bool headers_end_stream = end_stream && body.empty();
    write_header_block(stream_id, encoder_.encode(headers), headers_end_stream);

    if (headers_end_stream) {
        finish_stream_output(stream_id, true);
        maybe_close_after_goaway();
        flush_writes();
        return;
    }

    const auto stream_it = streams_.find(stream_id);
    if (stream_it != streams_.end()) {
        stream_it->second->on_send_headers(false);
    }

    write_body_frames(stream_id, reinterpret_cast<const byte_t*>(body.data()), body.size(), end_stream);
    flush_pending_output(stream_id);
    flush_writes();
}

void http2_connection::send_headers(uint32_t stream_id, const vector<hpack_header_field>& headers, bool end_stream) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    if (peer_goaway_received_ && is_server_stream(stream_id) && stream_id > peer_last_stream_id_) {
        return;
    }
    if (!streams_.contains(stream_id)) {
        if (!draining_ && stream_id > last_stream_id_ && (stream_id & 1U) != 0) {
            last_stream_id_ = stream_id;
            auto upgraded = make_unique<http2_stream>(stream_id);
            upgraded->on_receive_headers(true);
            streams_[stream_id] = move(upgraded);
            priority_tree_.update(stream_id, http2_priority{0, 15, false});
        } else if (stream_id != 0) {
            return;
        }
    }

    write_header_block(stream_id, encoder_.encode(headers), end_stream);
    if (end_stream) {
        finish_stream_output(stream_id, true);
    } else {
        const auto it = streams_.find(stream_id);
        if (it != streams_.end()) {
            it->second->on_send_headers(false);
        }
    }
    flush_pending_output(stream_id);
    maybe_close_after_goaway();
    flush_writes();
}

void http2_connection::send_data(uint32_t stream_id, string_view data, bool end_stream) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    if (peer_goaway_received_ && is_server_stream(stream_id) && stream_id > peer_last_stream_id_) {
        return;
    }
    if (!streams_.contains(stream_id)) {
        return;
    }
    write_body_frames(stream_id, reinterpret_cast<const byte_t*>(data.data()), data.size(), end_stream);
    flush_pending_output(stream_id);
    flush_writes();
}

void http2_connection::send_trailers(uint32_t stream_id, const vector<hpack_header_field>& trailers) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    if (peer_goaway_received_ && is_server_stream(stream_id) && stream_id > peer_last_stream_id_) {
        return;
    }
    if (!streams_.contains(stream_id)) {
        return;
    }
    auto& out = outbound_[stream_id];
    out.trailers = encoder_.encode(trailers);
    out.has_trailers = true;
    out.end_stream = true;
    flush_pending_output(stream_id);
    flush_writes();
}

void http2_connection::write_body_frames(uint32_t stream_id, const byte_t* data, size_t len, bool end_stream) {
    if (len == 0 && !end_stream) {
        return;
    }
    auto& out = outbound_[stream_id];
    if (data != nullptr && len > 0) {
        out.data.insert(out.data.end(), data, data + len);
    }
    if (end_stream) {
        out.end_stream = true;
    }
}

bool http2_connection::has_pending_ancestor(const uint32_t stream_id) const {
    uint32_t current = priority_tree_.parent(stream_id);
    size_t guard = 0;
    while (current != 0 && guard++ <= priority_tree_.size()) {
        const auto it = outbound_.find(current);
        if (it != outbound_.end() && !it->second.data.empty() && streams_.contains(current) &&
            !send_flow_control_.window(current).is_zero()) {
            return true;
        }
        current = priority_tree_.parent(current);
    }
    return false;
}

void http2_connection::flush_pending_output(uint32_t /*stream_id*/) { flush_pending_output(); }

void http2_connection::flush_pending_output() {
    constexpr auto scheduler_round_budget = 65536_B;

    struct ready_stream {
        uint32_t id;
        uint32_t weight;
    };

    while (!closed_) {
        const byte_size connection_window = send_flow_control_.connection_window();
        if (connection_window.is_zero()) {
            break;
        }

        vector<ready_stream> ready;
        uint64_t total_weight = 0;
        for (const auto& entry: outbound_) {
            const uint32_t stream_id = entry.first;
            if (entry.second.data.empty() || !streams_.contains(stream_id)) {
                continue;
            }
            if (send_flow_control_.window(stream_id).is_zero()) {
                continue;
            }
            if (has_pending_ancestor(stream_id)) {
                continue;
            }
            const uint32_t weight = priority_tree_.effective_weight(stream_id);
            ready.push_back({stream_id, weight});
            total_weight += weight;
        }
        if (ready.empty() || total_weight == 0) {
            break;
        }

        sort(ready.begin(), ready.end(), [](const ready_stream& lhs, const ready_stream& rhs) {
            if (lhs.weight != rhs.weight) {
                return lhs.weight > rhs.weight;
            }
            return lhs.id < rhs.id;
        });

        const byte_size budget = min(connection_window, scheduler_round_budget);
        bool progressed = false;
        for (const auto& candidate: ready) {
            uint64_t quota = budget.bytes() * candidate.weight / total_weight;
            if (quota == 0) {
                quota = 1;
            }
            size_t sent = 0;
            while (sent < quota) {
                const auto it = outbound_.find(candidate.id);
                if (it == outbound_.end() || it->second.data.empty()) {
                    break;
                }
                auto& out = it->second;
                const byte_size available =
                        min(send_flow_control_.window(candidate.id), send_flow_control_.connection_window());
                if (available.is_zero()) {
                    break;
                }
                const auto remaining_quota = static_cast<size_t>(quota - sent);
                const size_t chunk = min<size_t>(min<size_t>(out.data.size(), available.bytes()),
                                                 min<size_t>(remote_frame_size().bytes(), remaining_quota));
                if (chunk == 0) {
                    break;
                }

                http2_data_frame frame;
                frame.stream_id = candidate.id;
                frame.end_stream = chunk == out.data.size() && out.end_stream && !out.has_trailers;
                frame.data.assign(out.data.begin(), out.data.begin() + static_cast<ptrdiff_t>(chunk));
                if (!send_flow_control_.consume(candidate.id, byte_size(chunk))) {
                    break;
                }
                write_frame(http2_framer::encode_data_frame(frame));
                out.data.erase(out.data.begin(), out.data.begin() + static_cast<ptrdiff_t>(chunk));
                if (frame.end_stream) {
                    out.end_stream_written = true;
                }
                sent += chunk;
                progressed = true;
                if (closed_) {
                    break;
                }
            }
            if (closed_) {
                break;
            }
        }
        if (!progressed) {
            break;
        }
    }

    if (closed_) {
        return;
    }

    vector<uint32_t> completed;
    for (auto& entry: outbound_) {
        auto& out = entry.second;
        if (!out.data.empty()) {
            continue;
        }
        if (out.has_trailers) {
            write_header_block(entry.first, out.trailers, true);
            out.trailers.clear();
            out.has_trailers = false;
            out.end_stream = true;
            out.end_stream_written = true;
            finish_stream_output(entry.first, true);
            completed.push_back(entry.first);
        } else if (out.end_stream) {
            if (!out.end_stream_written) {
                // A zero-length body still needs an END_STREAM marker.
                http2_data_frame frame;
                frame.stream_id = entry.first;
                frame.end_stream = true;
                write_frame(http2_framer::encode_data_frame(frame));
            }
            finish_stream_output(entry.first, false);
            completed.push_back(entry.first);
        } else {
            completed.push_back(entry.first);
        }
    }
    for (const uint32_t stream_id: completed) {
        outbound_.erase(stream_id);
    }
    maybe_close_after_goaway();
}

void http2_connection::finish_stream_output(uint32_t stream_id, bool via_headers) {
    const auto it = streams_.find(stream_id);
    if (it == streams_.end()) {
        return;
    }
    if (via_headers) {
        it->second->on_send_headers(true);
    } else {
        it->second->on_send_data(true);
    }
    if (it->second->is_closed()) {
        streams_.erase(it);
        request_meta_.erase(stream_id);
        priority_tree_.remove(stream_id);
    }
}

void http2_connection::write_header_block(uint32_t stream_id, const byte_vector& header_block, bool end_stream) {
    const auto max_frame = static_cast<uint32_t>(remote_frame_size().bytes());

    if (header_block.size() > max_frame) {
        size_t offset = 0;
        bool first = true;
        while (offset < header_block.size()) {
            const size_t chunk_size = min<size_t>(header_block.size() - offset, max_frame);
            const bool is_last = (offset + chunk_size >= header_block.size());
            if (first) {
                http2_headers_frame frame;
                frame.stream_id = stream_id;
                frame.header_block.assign(header_block.begin() + static_cast<ptrdiff_t>(offset),
                                          header_block.begin() + static_cast<ptrdiff_t>(offset + chunk_size));
                frame.end_headers = is_last;
                // END_STREAM is a HEADERS flag; CONTINUATION cannot carry it.
                frame.end_stream = end_stream;
                write_frame(http2_framer::encode_headers_frame(frame));
                first = false;
            } else {
                http2_continuation_frame frame;
                frame.stream_id = stream_id;
                frame.header_block.assign(header_block.begin() + static_cast<ptrdiff_t>(offset),
                                          header_block.begin() + static_cast<ptrdiff_t>(offset + chunk_size));
                frame.end_headers = is_last;
                write_frame(http2_framer::encode_continuation_frame(frame));
            }
            offset += chunk_size;
        }
        return;
    }

    http2_headers_frame frame;
    frame.stream_id = stream_id;
    frame.header_block = header_block;
    frame.end_headers = true;
    frame.end_stream = end_stream;
    write_frame(http2_framer::encode_headers_frame(frame));
}

void http2_connection::write_frame(const byte_vector& frame) {
    constexpr auto max_write_buffer_size = 4_MB; // 4 MB

    if (frame.empty()) {
        return;
    }
    unique_lock<mutex> lk(write_mutex_);
    if (write_buffer_.size() + frame.size() > max_write_buffer_size.bytes()) {
        write_buffer_.clear();
        lk.unlock_quiet();
        connection_error(http2_error::enhance_your_calm, "write buffer overflow");
        return;
    }
    write_buffer_.insert(write_buffer_.end(), frame.begin(), frame.end());
}

void http2_connection::flush_writes() {
    output_sink sink;
    byte_vector chunk;
    {
        unique_lock<mutex> lk(write_mutex_);
        if (write_buffer_.empty()) {
            return;
        }
        if (output_sink_) {
            // In-memory sinks never block, so deliver synchronously outside the lock.
            sink = output_sink_;
            chunk.swap(write_buffer_);
        } else if (writer_running_) {
            writer_cv_.notify_one();
            return;
        } else {
            chunk.swap(write_buffer_);
        }
    }
    if (sink) {
        sink(chunk.data(), chunk.size());
        return;
    }
    // TODO: P2 TLS connections still perform blocking send_all on the reactor thread (the writer thread is only used
    // for plaintext sockets). Move TLS writes to a single-I/O-owner strand so slow TLS peers cannot stall the reactor.
    if (socket_ != nullptr) {
        try {
            lock<mutex> io_lk(io_mutex_);
            socket_->send_all(memory_view<const char>(reinterpret_cast<const char*>(chunk.data()), chunk.size()));
        } catch (...) {
            // A partial write cannot be retried from the start of the frame.
            close_connection(http2_error::internal_error);
            return;
        }
    }
}

void http2_connection::writer_loop() {
    unique_lock<mutex> lk(write_mutex_);
    for (;;) {
        writer_cv_.wait(lk, [this] { return writer_stop_ || !write_buffer_.empty(); });
        if (write_buffer_.empty()) {
            if (writer_stop_) {
                break;
            }
            continue;
        }
        writer_busy_ = true;
        byte_vector chunk;
        chunk.swap(write_buffer_);
        lk.unlock_quiet();
        bool ok = true;
        try {
            lock<mutex> io_lk(io_mutex_);
            socket_->send_all(memory_view<const char>(reinterpret_cast<const char*>(chunk.data()), chunk.size()));
        } catch (...) {
            ok = false;
        }
        lk.lock_quiet();
        writer_busy_ = false;
        writer_cv_.notify_all();
        if (!ok) {
            auto weak_self = weak_from_this();
            lk.unlock_quiet();
            if (ctx_ != nullptr) {
                ctx_->dispatch([weak_self] {
                    if (const auto self = weak_self.lock()) {
                        lock<recursive_mutex> guard(self->stream_mutex_);
                        self->close_connection(http2_error::internal_error);
                    }
                });
            }
            return;
        }
    }
}

void http2_connection::stop_writer() {
    thread to_join;
    {
        unique_lock<mutex> lk(write_mutex_);
        if (!writer_thread_.joinable()) {
            writer_running_ = false;
            return;
        }
        writer_stop_ = true;
        writer_cv_.notify_all();
        to_join = move(writer_thread_);
        writer_running_ = false;
    }
    if (to_join.joinable()) {
        to_join.join();
    }
}

void http2_connection::drain_writer(const milliseconds max_wait) {
    unique_lock<mutex> lk(write_mutex_);
    if (!writer_running_) {
        return;
    }
    writer_cv_.notify_one();
    writer_cv_.wait_for(lk, max_wait, [this] { return write_buffer_.empty() && !writer_busy_; });
}

void http2_connection::send_rst_stream(uint32_t stream_id, http2_error error) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    http2_rst_stream_frame frame;
    frame.stream_id = stream_id;
    frame.error_code = error;
    write_frame(http2_framer::encode_rst_stream_frame(frame));

    streams_.erase(stream_id);
    erase_pending(stream_id);
    release_withheld_credit(stream_id, true);
    outbound_.erase(stream_id);
    request_meta_.erase(stream_id);
    priority_tree_.remove(stream_id);
}

void http2_connection::send_goaway(http2_error error, string_view debug_data) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    write_goaway(draining_ ? drain_last_stream_id_ : last_stream_id_, error, debug_data);
    close_connection(error);
}

void http2_connection::write_goaway(const uint32_t last_stream_id, const http2_error error,
                                    const string_view debug_data) {
    http2_goaway_frame frame;
    frame.last_stream_id = last_stream_id;
    frame.error_code = error;
    for (const char c: debug_data) {
        frame.debug_data.push_back(static_cast<byte_t>(c));
    }
    write_frame(http2_framer::encode_goaway_frame(frame));
}

void http2_connection::start_graceful_shutdown(const milliseconds timeout) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_ || draining_) {
        return;
    }
    if (!started_) {
        close_connection(http2_error::no_error);
        return;
    }
    draining_ = true;
    drain_last_stream_id_ = last_stream_id_;
    write_goaway(drain_last_stream_id_, http2_error::no_error, {});
    const auto weak_self = weak_from_this();
    if (timeout <= milliseconds(0) || weak_self.expired() || ctx_ == nullptr) {
        close_connection(http2_error::no_error);
        return;
    }
    flush_writes();
    maybe_close_after_goaway();
    if (!closed_) {
        drain_timer_ = ctx_->schedule_timer(timeout, [weak_self] {
            if (const auto self = weak_self.lock()) {
                lock<recursive_mutex> guard(self->stream_mutex_);
                self->drain_timer_.reset();
                self->close_connection(http2_error::no_error);
            }
        });
    }
}

void http2_connection::release_stream(uint32_t stream_id) {
    const bool stream_open = streams_.contains(stream_id);
    erase_pending(stream_id);
    release_withheld_credit(stream_id, stream_open);
    streams_.erase(stream_id);
    outbound_.erase(stream_id);
    request_meta_.erase(stream_id);
    priority_tree_.remove(stream_id);
}

void http2_connection::erase_pending(const uint32_t stream_id) {
    const auto it = pending_.find(stream_id);
    if (it == pending_.end()) {
        return;
    }
    const size_t buffered = it->second.data.size();
    buffered_body_bytes_ = buffered >= buffered_body_bytes_ ? 0 : buffered_body_bytes_ - buffered;
    pending_.erase(it);
}

void http2_connection::release_withheld_credit(const uint32_t stream_id, const bool stream_open) {
    const auto it = withheld_credit_.find(stream_id);
    if (it == withheld_credit_.end()) {
        return;
    }
    const size_t amount = it->second;
    withheld_credit_.erase(it);
    if (amount == 0) {
        return;
    }
    send_window_update(0, byte_size{amount});
    if (stream_open) {
        send_window_update(stream_id, byte_size{amount});
    }
}

void http2_connection::send_oversized_headers(uint32_t stream_id) {
    // RFC 7540 §10.5: reject an oversized header list with 431 instead of breaking the connection.
    vector<hpack_header_field> headers;
    headers.push_back({":status", "431"});
    write_header_block(stream_id, encoder_.encode(headers), true);
    release_stream(stream_id);
}

void http2_connection::dispatch_request(uint32_t stream_id) {
    // A RST_STREAM may have closed the stream between DATA arrival and dispatch; never answer a reset stream.
    if (!streams_.contains(stream_id)) {
        return;
    }
    const auto it = pending_.find(stream_id);
    if (it == pending_.end()) {
        return;
    }
    auto& ps = it->second;
    const bool streaming_consumer = data_handler_ && !data_handler_buffers_;

    if (ps.has_content_length && ps.received_body_bytes_ != ps.content_length) {
        // RFC 7540 §8.1.2.6: a content-length mismatch makes the request malformed (stream error).
        send_rst_stream(stream_id, http2_error::protocol_error);
        return;
    }

    const byte_t* body = ps.data.empty() ? nullptr : ps.data.data();
    const size_t body_len = ps.data.size();

    if (router_ != nullptr && !streaming_consumer) {
        route_stream(stream_id, ps.headers, ps.trailers, body, body_len, true);
    } else {
        if (trailer_handler_ && !ps.trailers.empty()) {
            trailer_handler_(stream_id, ps.trailers);
        }
        // A streaming consumer already received the body through data_handler and must not get a second copy.
        if (stream_handler_ && !streaming_consumer) {
            stream_handler_(stream_id, ps.headers, body, body_len, true);
        }
    }

    erase_pending(stream_id);
    release_withheld_credit(stream_id, true);
    const auto stream = streams_.find(stream_id);
    if (stream != streams_.end() && stream->second->is_closed()) {
        release_stream(stream_id);
    }
    maybe_close_after_goaway();
}

void http2_connection::maybe_close_after_goaway() {
    if (!peer_goaway_received_ && !draining_) {
        return;
    }
    if (peer_goaway_received_ && !draining_ && !peer_goaway_closes_connection_) {
        return;
    }
    if (!streams_.empty() || !pending_.empty() || !outbound_.empty()) {
        return;
    }
    close_connection(http2_error::no_error);
}

void http2_connection::cancel_drain_timer() {
    if (drain_timer_) {
        ctx_->cancel_timer(*drain_timer_);
        drain_timer_.reset();
    }
}

void http2_connection::route_stream(uint32_t stream_id, const vector<hpack_header_field>& headers,
                                    const vector<hpack_header_field>& trailers, const byte_t* data, size_t data_len,
                                    bool end_stream) {
    if (router_ == nullptr) {
        return;
    }

    remember_request_meta(stream_id, headers);
    http_request request;
    request.version = "HTTP/2";
    request.secure_transport = socket_ != nullptr && socket_->is_ssl();

    for (const auto& h: headers) {
        if (h.name == ":method") {
            request.method = http_method(h.value);
        } else if (h.name == ":path") {
            const size_t query_pos = h.value.find('?');
            if (query_pos != string::npos) {
                request.path = h.value.substr(0, query_pos);
                request.query = h.value.substr(query_pos + 1);
            } else {
                request.path = h.value;
            }
        } else if (h.name == ":authority") {
            request.set_header("Host", h.value);
        } else if (h.name == ":scheme") {
            request.set_header("X-Forwarded-Proto", h.value);
        } else if (!h.name.starts_with(":")) {
            request.set_header(h.name.view(), h.value);
        }
    }

    for (const auto& t: trailers) {
        if (!t.name.starts_with(":")) {
            request.trailers[t.name] = t.value;
        }
    }

    if (data != nullptr && data_len > 0) {
        request.body.assign(reinterpret_cast<const char*>(data), data_len);
    }

    auto weak_self = weak_from_this();
    request.push_callback = [weak_self, stream_id](const string_view path,
                                                   const flat_unordered_map<string, string>& push_headers) {
        const auto self = weak_self.lock();
        if (!self) {
            return false;
        }
        return self->push_resource(stream_id, path, push_fields_from_headers(push_headers));
    };

    const bool head_request = request.method.is_head();
    dispatch_application(move(request), [weak_self, stream_id, end_stream, head_request](http_response response) {
        const auto self = weak_self.lock();
        if (!self) {
            return;
        }
        lock<recursive_mutex> lk(self->stream_mutex_);
        if (self->closed_) {
            return;
        }
        if (head_request) {
            response.body.clear();
            response.body_ref = {};
            response.stream_body = {};
        }
        self->send_http_response(stream_id, response, end_stream);
    });
}

bool http2_connection::write_stream_data(const uint32_t stream_id, const string_view chunk) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return false;
    }
    const auto stream_it = streams_.find(stream_id);
    if (stream_it == streams_.end() || stream_it->second->is_closed()) {
        return false;
    }

    write_body_frames(stream_id, reinterpret_cast<const byte_t*>(chunk.data()), chunk.size(), false);
    flush_pending_output(stream_id);
    flush_writes();
    if (closed_) {
        return false;
    }

    const auto pending = outbound_.find(stream_id);
    if (pending == outbound_.end()) {
        return true;
    }
    // Backpressure: refuse more chunks once the unsent (window-blocked) buffer exceeds the limit.
    return pending->second.data.size() <= stream_backpressure_limit_.bytes();
}

void http2_connection::send_http_response(uint32_t stream_id, const http_response& response, bool end_stream) {
    if (!response.redirect_url.empty()) {
        http_response redirect = response;
        const auto status = static_cast<uint16_t>(redirect.status);
        if (status < 300 || status >= 400) {
            redirect.status = http_status::found;
        }
        redirect.set_header("location", move(redirect.redirect_url));
        redirect.redirect_url.clear();
        redirect.body.clear();
        redirect.body_ref = {};
        redirect.stream_body = {};
        redirect.trailers.clear();
        send_http_response(stream_id, redirect, end_stream);
        return;
    }
    const auto status_code = static_cast<uint16_t>(response.status);
    if (status_code < 200) {
        return;
    }

    if (response.is_streaming() && response.allows_body()) {
        flat_unordered_map<string, string> headers = response.headers;
        for (auto it = headers.begin(); it != headers.end();) {
            const string lower = it->first.lowercase();
            if (lower == "content-length" || lower == "transfer-encoding" || lower == "connection" ||
                lower == "keep-alive" || lower == "proxy-connection" || lower == "upgrade") {
                it = headers.erase(it);
            } else {
                ++it;
            }
        }

        auto hpack_headers = response_headers_to_hpack(status_code, headers);
        for (const auto& cookie: response.cookies) {
            hpack_headers.push_back({"set-cookie", cookie.to_string()});
        }
        const vector<hpack_header_field> hpack_trailers = response_trailers_to_hpack(response.trailers);
        send_headers(stream_id, hpack_headers, false);
        if (closed_ || !streams_.contains(stream_id)) {
            return;
        }

        bool write_failed = false;
        const auto write_chunk = [this, stream_id, &write_failed](const string_view chunk) -> bool {
            if (write_failed || closed_) {
                return false;
            }
            if (chunk.empty()) {
                // An empty DATA frame is reserved for the END_STREAM marker written below.
                return true;
            }
            if (!write_stream_data(stream_id, chunk)) {
                write_failed = true;
                return false;
            }
            return true;
        };

        bool producer_failed = false;
        try {
            response.stream_body(write_chunk);
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            producer_failed = true;
        } catch (...) {
            NEFORCE_REPORT_EXCEPTION(value_exception("unknown exception in HTTP/2 stream body"));
            producer_failed = true;
        }

        if (closed_) {
            return;
        }
        if (producer_failed) {
            // The response is already committed; reset the stream instead of leaving it half open.
            send_rst_stream(stream_id, http2_error::internal_error);
            return;
        }
        if (!end_stream) {
            return;
        }

        lock<recursive_mutex> lk(stream_mutex_);
        if (closed_ || !streams_.contains(stream_id)) {
            return;
        }
        if (!hpack_trailers.empty()) {
            send_trailers(stream_id, hpack_trailers);
            return;
        }
        write_body_frames(stream_id, nullptr, 0, true);
        flush_pending_output(stream_id);
        flush_writes();
        return;
    }

    vector<hpack_header_field> headers = response_headers_to_hpack(status_code, response.headers);
    for (const auto& cookie: response.cookies) {
        headers.push_back({"set-cookie", cookie.to_string()});
    }
    vector<hpack_header_field> trailers = response_trailers_to_hpack(response.trailers);
    const string_view body = response.allows_body() ? response.body_view() : string_view{};

    if (!trailers.empty() && body.empty()) {
        // Trailers-only response: merge trailers into the initial HEADERS and end the stream there.
        for (auto& trailer: trailers) {
            headers.push_back(move(trailer));
        }
        send_response(stream_id, headers, {}, true);
    } else if (!trailers.empty()) {
        send_response(stream_id, headers, body, false);
        send_trailers(stream_id, trailers);
    } else {
        send_response(stream_id, headers, body, end_stream);
    }
}

void http2_connection::stop() {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    closed_ = true;
    cancel_drain_timer();
    drain_writer(milliseconds{500});
    stop_writer();
    unregister_io();
}

void http2_connection::unregister_io() {
    if (io_registered_) {
        io_registered_ = false;
        ctx_->remove_fd(socket_->native_handle());
    }
}

void http2_connection::set_client_preface_handler(function<void()> handler) {
    lock<recursive_mutex> lk(stream_mutex_);
    client_preface_handler_ = move(handler);
}

void http2_connection::close_connection(http2_error error) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    closed_ = true;
    cancel_drain_timer();

    flush_writes();
    drain_writer(milliseconds{1000});
    if (socket_ && socket_->is_open()) {
        static_cast<void>(socket_->shutdown_send());
    }

    stop_writer();
    unregister_io();

    if (close_handler_) {
        close_handler_(static_cast<uint32_t>(error));
    }
}

void http2_connection::apply_initial_client_settings(const http2_settings_frame& frame) {
    remote_settings_.apply_remote_settings(frame);
    encoder_.set_max_table_size(remote_settings_.header_table_size());
    static_cast<void>(send_flow_control_.set_initial_window(remote_settings_.initial_window_size()));
}

void http2_connection::set_stream_handler(stream_handler handler) { stream_handler_ = move(handler); }

void http2_connection::set_data_handler(data_handler handler, const bool buffer_body) {
    lock<recursive_mutex> lk(stream_mutex_);
    data_handler_ = move(handler);
    data_handler_buffers_ = buffer_body;
}

void http2_connection::set_trailer_handler(trailer_handler handler) { trailer_handler_ = move(handler); }

void http2_connection::set_max_concurrent_streams(const uint32_t value) {
    if (value > 0) {
        local_settings_.set(http2_settings_id::max_concurrent_streams, value);
    }
}

void http2_connection::set_max_request_body_size(byte_size value) noexcept { max_request_body_size_ = value; }

void http2_connection::set_max_total_buffered_body_size(const byte_size value) noexcept {
    max_total_buffered_body_size_ = value;
}

void http2_connection::set_max_header_block_size(byte_size value) noexcept { max_header_block_size_ = value; }

void http2_connection::set_max_priority_nodes(byte_size value) noexcept { max_priority_nodes_ = value; }

void http2_connection::set_stream_backpressure_limit(const byte_size bytes) {
    lock<recursive_mutex> lk(stream_mutex_);
    stream_backpressure_limit_ = bytes == 0 ? 64_KB : bytes;
}

void http2_connection::set_router(http_router* router) { router_ = router; }

void http2_connection::dispatch_application(http_request request, function<void(http_response)> callback) {
    try {
        normalize_request(request);
    } catch (const http_exception& e) {
        http_response response;
        response.status = e.code().value() == 0 ? http_status::bad_request : static_cast<http_status>(e.code().value());
        callback(move(response));
        return;
    }
    if (application_ == nullptr) {
        auto observation = make_shared<inner::request_observation>(request);
        router_->handle_request_async(
                move(request), [observation = move(observation), callback = move(callback)](http_response response) {
                    observation->finish(response);
                    callback(move(response));
                });
        return;
    }
    application_->handle_request_with_forward_async(
            move(request),
            [callback = move(callback)](http_request&, http_response response) { callback(move(response)); });
}

void http2_connection::set_close_handler(close_handler handler) { close_handler_ = move(handler); }

http2_settings& http2_connection::local_settings() noexcept { return local_settings_; }

const http2_settings& http2_connection::remote_settings() const noexcept { return remote_settings_; }

bool http2_connection::is_closed() const noexcept { return closed_; }

uint32_t http2_connection::last_stream_id() const noexcept { return last_stream_id_; }

uint32_t http2_connection::last_promised_stream_id() const noexcept { return last_promised_stream_id_; }

const http2_priority_tree& http2_connection::priority_tree() const noexcept { return priority_tree_; }

void http2_connection::handle_upgrade_request(uint32_t stream_id, const vector<hpack_header_field>& headers,
                                              const byte_t* data, size_t data_len, bool end_stream) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    if (!streams_.contains(stream_id)) {
        if (stream_id == 0 || (stream_id & 1U) == 0) {
            return;
        }
        auto upgraded = make_unique<http2_stream>(stream_id);
        upgraded->on_receive_headers(end_stream);
        streams_[stream_id] = move(upgraded);
        last_stream_id_ = max(stream_id, last_stream_id_);
        priority_tree_.update(stream_id, http2_priority{0, 15, false});
    }
    remember_request_meta(stream_id, headers);
    route_stream(stream_id, headers, {}, data, data_len, end_stream);
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
