#include <NeForce/core/memory/byte_cursor.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/http/http2_connection.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <algorithm>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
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
} // namespace


http2_connection::http2_connection(unique_ptr<tcp_socket> socket, reactor& ctx) :
socket_(move(socket)),
ctx_(&ctx),
encoder_(remote_settings_.header_table_size()),
decoder_(local_settings_.header_table_size()),
send_flow_control_(http2_default_initial_window_size),
receive_flow_control_(http2_default_initial_window_size) {
    framer_.set_max_frame_size(local_settings_.max_frame_size());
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

uint32_t http2_connection::remote_frame_size() const noexcept {
    const uint32_t size = remote_settings_.max_frame_size();
    if (size < http2_min_max_frame_size || size > http2_max_max_frame_size) {
        return http2_max_frame_size;
    }
    return size;
}

void http2_connection::start() {
    if (started_ || closed_) {
        return;
    }
    started_ = true;

    framer_.set_max_frame_size(local_settings_.max_frame_size());
    send_flow_control_.set_initial_window(remote_settings_.initial_window_size());
    receive_flow_control_.set_initial_window(local_settings_.initial_window_size());

    if (socket_ != nullptr && ctx_ != nullptr) {
        auto weak_self = weak_from_this();
        ctx_->add_fd(
                socket_->native_handle(), epoll_event::in,
                [weak_self](native_socket_type, epoll_event, error_code) {
                    const auto self = weak_self.lock();
                    if (!self || self->closed_) {
                        return;
                    }
                    self->on_readable(0, epoll_event::none, error_code{});
                },
                false);
    }

    // RFC 7540 §3.5: the server connection preface is the SETTINGS frame sent from local settings.
    uint32_t max_frame_size = local_settings_.max_frame_size();
    if (max_frame_size < http2_min_max_frame_size || max_frame_size > http2_max_max_frame_size) {
        max_frame_size = http2_max_frame_size;
    }
    http2_settings_frame settings;
    settings.entries.push_back({http2_settings_id::header_table_size, local_settings_.header_table_size()});
    settings.entries.push_back({http2_settings_id::max_concurrent_streams, local_settings_.max_concurrent_streams()});
    settings.entries.push_back({http2_settings_id::initial_window_size, local_settings_.initial_window_size()});
    settings.entries.push_back({http2_settings_id::max_frame_size, max_frame_size});
    settings.entries.push_back({http2_settings_id::max_header_list_size, local_settings_.max_header_list_size()});

    write_frame(http2_framer::encode_settings_frame(settings));
    flush_writes();
}

void http2_connection::set_output_sink(output_sink sink) {
    lock<recursive_mutex> lk(stream_mutex_);
    output_sink_ = move(sink);
    flush_writes();
}

void http2_connection::on_readable(native_socket_type /*fd*/, epoll_event /*events*/, error_code /*ec*/) {
    if (closed_) {
        return;
    }
    byte_t buffer[16384];
    const ssize_t received = socket_->receive(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
    if (received <= 0) {
        const auto* ssl = dynamic_cast<ssl_socket*>(socket_.get());
        if (received == 0 && ssl != nullptr && ssl->read_would_block()) {
            return;
        }
        lock<recursive_mutex> lk(stream_mutex_);
        close_connection(received == 0 ? http2_error::no_error : http2_error::internal_error);
        return;
    }
    process_input(buffer, static_cast<size_t>(received));
}

void http2_connection::on_writable(native_socket_type /*fd*/, epoll_event /*events*/, error_code /*ec*/) {
    flush_writes();
}

void http2_connection::process_input(const byte_t* data, size_t len) {
    constexpr size_t MAX_READ_BUFFER_SIZE = 65536; // 64 KB

    lock<recursive_mutex> lk(stream_mutex_);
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
    flush_writes();
}

void http2_connection::handle_frame(http2_frame_type type, http2_flag flags, uint32_t stream_id, const byte_t* payload,
                                    size_t len) {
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

    if (peer_goaway_received_ && stream_id != 0 && stream_id > peer_last_stream_id_) {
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
    const uint32_t flow_length = static_cast<uint32_t>(min<size_t>(len, http2_max_window_size));
    if (!receive_flow_control_.can_send(stream_id, flow_length) ||
        !receive_flow_control_.consume(stream_id, flow_length)) {
        connection_error(http2_error::flow_control_error, "DATA exceeded receive window");
        return;
    }
    if (flow_length > 0) {
        send_window_update(0, flow_length);
        send_window_update(stream_id, flow_length);
    }
    if (closed_) {
        return;
    }

    const auto pending_it = pending_.find(stream_id);
    if (pending_it == pending_.end()) {
        send_rst_stream(stream_id, http2_error::stream_closed);
        return;
    }
    pending_it->second.data.insert(pending_it->second.data.end(), data.begin(), data.end());

    if (end_stream) {
        pending_it->second.end_stream = true;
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
    if (parsed.has_priority) {
        if (parsed.priority.stream_dependency == stream_id) {
            send_rst_stream(stream_id, http2_error::protocol_error);
            return;
        }
        stream_priorities_[stream_id] = parsed.priority.weight;
    }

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
        ps.refused = streams_.size() >= limit;
        ps.end_stream = end_stream;

        streams_[stream_id] = make_unique<http2_stream>(stream_id);
        pending_[stream_id] = move(ps);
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

void http2_connection::handle_priority_frame(uint32_t stream_id, const byte_t* payload, size_t len) {
    // RFC 7540 §6.3: a length other than 5 octets is a stream error of type FRAME_SIZE_ERROR.
    if (len != 5) {
        send_rst_stream(stream_id, http2_error::frame_size_error);
        return;
    }
    byte_cursor cur(payload, len);
    auto dependency_opt = cur.try_read_be32();
    auto weight_opt = cur.try_read_byte();
    if (!dependency_opt || !weight_opt) {
        return;
    }
    if ((*dependency_opt & 0x7FFFFFFF) == stream_id) {
        send_rst_stream(stream_id, http2_error::protocol_error);
        return;
    }
    stream_priorities_[stream_id] = *weight_opt;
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

    byte_cursor cur(payload, len);
    http2_settings_frame settings;
    while (cur.remaining() >= 6) {
        auto id_opt = cur.try_read_be16();
        auto value_opt = cur.try_read_be32();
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
    byte_cursor cur(payload, len);
    auto data_opt = cur.try_read_be64();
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
    byte_cursor cur(payload, len);
    auto stream_opt = cur.try_read_be32();
    const auto code_opt = cur.try_read_be32();
    if (!stream_opt || !code_opt) {
        return;
    }

    peer_goaway_received_ = true;
    const uint32_t last_stream_id = *stream_opt & 0x7FFFFFFF;
    peer_last_stream_id_ = min(last_stream_id, peer_last_stream_id_);

    // RFC 7540 §6.8: streams above the peer's last processed id will never be answered.
    vector<uint32_t> dropped;
    for (const auto& entry: streams_) {
        if (entry.first > peer_last_stream_id_) {
            dropped.push_back(entry.first);
        }
    }
    for (const uint32_t id: dropped) {
        streams_.erase(id);
        pending_.erase(id);
        outbound_.erase(id);
        stream_priorities_.erase(id);
    }

    maybe_close_after_goaway();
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
    streams_.erase(stream_id);
    pending_.erase(stream_id);
    outbound_.erase(stream_id);
    stream_priorities_.erase(stream_id);
}

void http2_connection::handle_window_update_frame(uint32_t stream_id, const byte_t* payload, size_t len) {
    if (len != 4) {
        connection_error(http2_error::frame_size_error, "WINDOW_UPDATE length is not 4");
        return;
    }
    byte_cursor cur(payload, len);
    auto increment_opt = cur.try_read_be32();
    if (!increment_opt) {
        return;
    }
    const uint32_t increment = *increment_opt & 0x7FFFFFFF;

    // RFC 7540 §6.9: a zero increment is a stream error on a stream and a connection error on stream 0.
    if (increment == 0) {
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

void http2_connection::send_window_update(uint32_t stream_id, uint32_t increment) {
    increment &= 0x7FFFFFFF;
    if (increment == 0) {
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
    if (closed_ || !remote_settings_.enable_push()) {
        return;
    }
    if (promised_stream_id == 0 || (promised_stream_id & 1U) != 0) {
        return;
    }
    if (stream_id == 0 || (stream_id & 1U) == 0) {
        return;
    }

    const byte_vector header_block = encoder_.encode(request_headers);
    const uint32_t max_frame = remote_frame_size();
    size_t offset = 0;
    bool first = true;

    while (offset < header_block.size()) {
        const size_t chunk_size = min<size_t>(header_block.size() - offset, max_frame);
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

    auto stream = make_unique<http2_stream>(promised_stream_id);
    stream->on_send_headers(false);
    streams_[promised_stream_id] = move(stream);
}

void http2_connection::send_response(uint32_t stream_id, const vector<hpack_header_field>& headers, string_view body,
                                     bool end_stream) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    if (peer_goaway_received_ && stream_id > peer_last_stream_id_) {
        return;
    }
    if (!streams_.contains(stream_id)) {
        if (stream_id > last_stream_id_ && (stream_id & 1U) != 0) {
            // h2c upgrade: stream 1 already carries a complete HTTP/1.1 request (RFC 7540 §3.2).
            last_stream_id_ = stream_id;
            auto upgraded = make_unique<http2_stream>(stream_id);
            upgraded->on_receive_headers(true);
            streams_[stream_id] = move(upgraded);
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
    if (peer_goaway_received_ && stream_id > peer_last_stream_id_) {
        return;
    }
    if (!streams_.contains(stream_id)) {
        if (stream_id > last_stream_id_ && (stream_id & 1U) != 0) {
            last_stream_id_ = stream_id;
            auto upgraded = make_unique<http2_stream>(stream_id);
            upgraded->on_receive_headers(true);
            streams_[stream_id] = move(upgraded);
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
    if (peer_goaway_received_ && stream_id > peer_last_stream_id_) {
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
    if (peer_goaway_received_ && stream_id > peer_last_stream_id_) {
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

void http2_connection::flush_pending_output(uint32_t stream_id) {
    const auto it = outbound_.find(stream_id);
    if (it == outbound_.end()) {
        return;
    }
    auto& out = it->second;
    const uint32_t max_frame = remote_frame_size();
    bool wrote_end_stream = false;

    while (!out.data.empty()) {
        const uint32_t available = min(send_flow_control_.window(stream_id), send_flow_control_.connection_window());
        if (available == 0) {
            break;
        }
        const size_t chunk = min<size_t>(min<size_t>(out.data.size(), available), max_frame);
        const bool last_chunk = (chunk == out.data.size());

        http2_data_frame frame;
        frame.stream_id = stream_id;
        frame.end_stream = last_chunk && out.end_stream && !out.has_trailers;
        frame.data.assign(out.data.begin(), out.data.begin() + static_cast<ptrdiff_t>(chunk));

        if (!send_flow_control_.consume(stream_id, static_cast<uint32_t>(chunk))) {
            break;
        }
        write_frame(http2_framer::encode_data_frame(frame));
        out.data.erase(out.data.begin(), out.data.begin() + static_cast<ptrdiff_t>(chunk));
        if (frame.end_stream) {
            wrote_end_stream = true;
        }
    }

    if (out.data.empty() && out.has_trailers) {
        write_header_block(stream_id, out.trailers, true);
        out.trailers.clear();
        out.has_trailers = false;
        out.end_stream = true;
        wrote_end_stream = true;
        finish_stream_output(stream_id, true);
    } else if (out.data.empty() && out.end_stream) {
        if (!wrote_end_stream) {
            // A zero-length body still needs an END_STREAM marker.
            http2_data_frame frame;
            frame.stream_id = stream_id;
            frame.end_stream = true;
            write_frame(http2_framer::encode_data_frame(frame));
            wrote_end_stream = true;
        }
        finish_stream_output(stream_id, false);
    }

    if (out.data.empty() && (wrote_end_stream || !out.end_stream)) {
        outbound_.erase(it);
        maybe_close_after_goaway();
    }
}

void http2_connection::flush_pending_output() {
    vector<uint32_t> stream_ids;
    stream_ids.reserve(outbound_.size());
    for (const auto& entry: outbound_) {
        stream_ids.push_back(entry.first);
    }
    for (const uint32_t stream_id: stream_ids) {
        flush_pending_output(stream_id);
    }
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
        stream_priorities_.erase(stream_id);
    }
}

void http2_connection::write_header_block(uint32_t stream_id, const byte_vector& header_block, bool end_stream) {
    const uint32_t max_frame = remote_frame_size();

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
                frame.end_stream = is_last && end_stream;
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
    constexpr size_t MAX_WRITE_BUFFER_SIZE = 4194304; // 4 MB

    if (frame.empty()) {
        return;
    }
    unique_lock<mutex> lk(write_mutex_);
    if (write_buffer_.size() + frame.size() > MAX_WRITE_BUFFER_SIZE) {
        write_buffer_.clear();
        lk.unlock_quiet();
        connection_error(http2_error::enhance_your_calm, "write buffer overflow");
        return;
    }
    write_buffer_.insert(write_buffer_.end(), frame.begin(), frame.end());
}

void http2_connection::flush_writes() {
    lock<mutex> lk(write_mutex_);
    if (write_buffer_.empty()) {
        return;
    }
    if (output_sink_) {
        output_sink_(write_buffer_.data(), write_buffer_.size());
        write_buffer_.clear();
        return;
    }
    if (socket_ != nullptr) {
        socket_->send_all(
                memory_view<const char>(reinterpret_cast<const char*>(write_buffer_.data()), write_buffer_.size()));
    }
    write_buffer_.clear();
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
    pending_.erase(stream_id);
    outbound_.erase(stream_id);
    stream_priorities_.erase(stream_id);
}

void http2_connection::send_goaway(http2_error error, string_view debug_data) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    http2_goaway_frame frame;
    frame.last_stream_id = last_stream_id_;
    frame.error_code = error;
    for (const char c: debug_data) {
        frame.debug_data.push_back(static_cast<byte_t>(c));
    }
    write_frame(http2_framer::encode_goaway_frame(frame));
    close_connection(error);
}

void http2_connection::release_stream(uint32_t stream_id) {
    streams_.erase(stream_id);
    pending_.erase(stream_id);
    outbound_.erase(stream_id);
    stream_priorities_.erase(stream_id);
}

void http2_connection::send_oversized_headers(uint32_t stream_id) {
    // RFC 7540 §10.5: reject an oversized header list with 431 instead of breaking the connection.
    vector<hpack_header_field> headers;
    headers.push_back({":status", "431"});
    write_header_block(stream_id, encoder_.encode(headers), true);
    release_stream(stream_id);
}

void http2_connection::dispatch_request(uint32_t stream_id) {
    const auto it = pending_.find(stream_id);
    if (it == pending_.end()) {
        return;
    }
    auto& ps = it->second;

    if (ps.has_content_length && static_cast<uint64_t>(ps.data.size()) != ps.content_length) {
        // RFC 7540 §8.1.2.6: a content-length mismatch makes the request malformed (stream error).
        send_rst_stream(stream_id, http2_error::protocol_error);
        return;
    }

    const byte_t* body = ps.data.empty() ? nullptr : ps.data.data();
    const size_t body_len = ps.data.size();

    if (router_ != nullptr) {
        route_stream(stream_id, ps.headers, ps.trailers, body, body_len, true);
    } else {
        if (trailer_handler_ && !ps.trailers.empty()) {
            trailer_handler_(stream_id, ps.trailers);
        }
        if (stream_handler_) {
            stream_handler_(stream_id, ps.headers, body, body_len, true);
        }
    }

    pending_.erase(stream_id);
    maybe_close_after_goaway();
}

void http2_connection::maybe_close_after_goaway() {
    if (!peer_goaway_received_) {
        return;
    }
    if (!streams_.empty() || !pending_.empty() || !outbound_.empty()) {
        return;
    }
    close_connection(http2_error::no_error);
}

void http2_connection::route_stream(uint32_t stream_id, const vector<hpack_header_field>& headers,
                                    const vector<hpack_header_field>& trailers, const byte_t* data, size_t data_len,
                                    bool end_stream) {
    if (router_ == nullptr) {
        return;
    }

    http_request request;
    request.version = "HTTP/2";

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
            if (h.value == "https") {
                request.secure_transport = true;
            }
        } else if (!h.name.starts_with(":")) {
            request.set_header(h.name, h.value);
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
    router_->handle_request_async(move(request), [weak_self, stream_id, end_stream](http_response response) {
        const auto self = weak_self.lock();
        if (!self || self->closed_) {
            return;
        }
        self->send_http_response(stream_id, response, end_stream);
    });
}

void http2_connection::send_http_response(uint32_t stream_id, const http_response& response, bool end_stream) {
    const auto status_code = static_cast<uint16_t>(response.status);
    if (status_code < 200) {
        return;
    }

    vector<hpack_header_field> headers = response_headers_to_hpack(status_code, response.headers);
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
    if (socket_ != nullptr && ctx_ != nullptr) {
        ctx_->remove_fd(socket_->native_handle());
    }
}

void http2_connection::close_connection(http2_error error) {
    if (closed_) {
        return;
    }
    closed_ = true;

    flush_writes();

    if (socket_ != nullptr && ctx_ != nullptr) {
        ctx_->remove_fd(socket_->native_handle());
    }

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

void http2_connection::set_trailer_handler(trailer_handler handler) { trailer_handler_ = move(handler); }

void http2_connection::set_max_concurrent_streams(const uint32_t value) {
    if (value > 0) {
        local_settings_.set(http2_settings_id::max_concurrent_streams, value);
    }
}

void http2_connection::set_router(http_router* router) { router_ = router; }

void http2_connection::set_close_handler(close_handler handler) { close_handler_ = move(handler); }

http2_settings& http2_connection::local_settings() noexcept { return local_settings_; }

const http2_settings& http2_connection::remote_settings() const noexcept { return remote_settings_; }

bool http2_connection::is_closed() const noexcept { return closed_; }

uint32_t http2_connection::last_stream_id() const noexcept { return last_stream_id_; }

void http2_connection::handle_upgrade_request(uint32_t stream_id, const vector<hpack_header_field>& headers,
                                              const byte_t* data, size_t data_len, bool end_stream) {
    lock<recursive_mutex> lk(stream_mutex_);
    if (closed_) {
        return;
    }
    route_stream(stream_id, headers, {}, data, data_len, end_stream);
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
