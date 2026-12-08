#include <NeForce/network/http/http3/quic_connection.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    void rebuild_ack_ranges(const vector<uint64_t>& received, vector<quic_ack_range>& ranges) {
        ranges.clear();
        if (received.empty()) {
            return;
        }
        size_t index = received.size() - 1;
        while (true) {
            quic_ack_range range;
            range.largest = received[index];
            range.smallest = range.largest;
            while (index > 0 && received[index - 1] + 1 == range.smallest) {
                range.smallest = received[index - 1];
                --index;
            }
            ranges.push_back(range);
            if (index == 0) {
                break;
            }
            --index;
        }
    }

    bool add_unique(vector<uint64_t>& values, uint64_t value) {
        if (find(values.begin(), values.end(), value) != values.end()) {
            return false;
        }
        values.push_back(value);
        sort(values.begin(), values.end());
        return true;
    }
} // namespace


void quic_ack_tracker::receive(const uint64_t packet_number) {
    if (!add_unique(received_, packet_number)) {
        return;
    }
    largest_ = received_.back();
    has_packet_ = true;
    rebuild_ack_ranges(received_, ranges_);
}

quic_frame quic_ack_tracker::make_ack() const {
    quic_frame frame;
    frame.type = quic_frame_type::ack;
    frame.largest_acknowledged = largest_;
    frame.ack_ranges = ranges_;
    return frame;
}

quic_connection::quic_connection(const quic_endpoint_role role, const byte_size initial_max_data,
                                 const byte_size initial_max_stream_data, const uint64_t initial_max_streams) :
role_(role),
max_data_local_(initial_max_data),
max_data_remote_(initial_max_data),
max_stream_data_local_(initial_max_stream_data),
max_stream_data_remote_(initial_max_stream_data),
max_streams_local_(initial_max_streams),
max_streams_bidi_remote_(initial_max_streams),
max_streams_uni_remote_(initial_max_streams),
next_bidi_(role == quic_endpoint_role::client ? 0 : 1),
next_uni_(role == quic_endpoint_role::client ? 2 : 3) {}

bool quic_connection::is_local_stream(const uint64_t stream_id) const noexcept {
    return (stream_id & 0x01U) == static_cast<uint64_t>(role_);
}

bool quic_connection::is_bidirectional_stream(const uint64_t stream_id) const noexcept {
    return (stream_id & 0x02U) == 0;
}

uint64_t quic_connection::next_stream_id(const bool bidirectional) const noexcept {
    return bidirectional ? next_bidi_ : next_uni_;
}

quic_ack_tracker& quic_connection::ack_for(const quic_packet_space space) noexcept {
    switch (space) {
        case quic_packet_space::initial:
            return ack_initial_;
        case quic_packet_space::handshake:
            return ack_handshake_;
        default:
            return ack_application_;
    }
}

const quic_ack_tracker& quic_connection::ack_for(const quic_packet_space space) const noexcept {
    switch (space) {
        case quic_packet_space::initial:
            return ack_initial_;
        case quic_packet_space::handshake:
            return ack_handshake_;
        default:
            return ack_application_;
    }
}

bool quic_connection::open_stream(const bool bidirectional, uint64_t& stream_id, quic_connection_error& error) {
    error = quic_connection_error::none;
    const uint64_t index = (bidirectional ? next_bidi_ : next_uni_) / 4;
    if (index >= (bidirectional ? max_streams_bidi_remote_ : max_streams_uni_remote_)) {
        error = quic_connection_error::stream_limit;
        return false;
    }
    stream_id = next_stream_id(bidirectional);
    if (bidirectional) {
        next_bidi_ += 4;
    } else {
        next_uni_ += 4;
    }

    quic_stream stream;
    stream.stream_id = stream_id;
    stream.state = quic_stream_state::open;
    stream.bidirectional = bidirectional;
    stream.locally_initiated = true;
    stream.max_send_data = max_stream_data_remote_;
    stream.max_receive_data = max_stream_data_local_;
    streams_[stream_id] = move(stream);
    return true;
}

quic_stream* quic_connection::ensure_stream(const uint64_t stream_id, quic_connection_error& error) {
    const auto existing = streams_.find(stream_id);
    if (existing != streams_.end()) {
        return &existing->second;
    }

    const bool local = is_local_stream(stream_id);
    if (local) {
        error = quic_connection_error::invalid_stream;
        return nullptr;
    }

    const bool bidirectional = is_bidirectional_stream(stream_id);
    size_t remote_count = 0;
    for (const auto& entry: streams_) {
        if (!entry.second.locally_initiated && entry.second.bidirectional == bidirectional) {
            ++remote_count;
        }
    }
    if (remote_count >= max_streams_local_) {
        error = quic_connection_error::stream_limit;
        return nullptr;
    }

    quic_stream stream;
    stream.stream_id = stream_id;
    stream.state = quic_stream_state::open;
    stream.bidirectional = bidirectional;
    stream.locally_initiated = false;
    stream.max_send_data = max_stream_data_remote_;
    stream.max_receive_data = max_stream_data_local_;
    streams_[stream_id] = move(stream);
    return &streams_[stream_id];
}

bool quic_connection::receive_stream(const quic_frame& frame, quic_connection_error& error) {
    error = quic_connection_error::none;
    if (frame.type != quic_frame_type::stream) {
        error = quic_connection_error::frame_error;
        return false;
    }
    quic_stream* stream = ensure_stream(frame.stream_id, error);
    if (stream == nullptr) {
        return false;
    }
    if (!stream->bidirectional && stream->locally_initiated) {
        error = quic_connection_error::invalid_stream;
        return false;
    }
    if (stream->state == quic_stream_state::closed) {
        error = quic_connection_error::stream_state;
        return false;
    }
    if (frame.offset.bytes() > quic_varint_max - frame.data.size()) {
        error = quic_connection_error::frame_error;
        return false;
    }

    const byte_size end = frame.offset + frame.data.size();
    if (stream->final_size_known && end > stream->final_size) {
        error = quic_connection_error::final_size;
        return false;
    }
    if (end > stream->max_receive_data) {
        error = quic_connection_error::stream_flow_control;
        return false;
    }

    byte_size skip;
    byte_size offset = frame.offset;
    if (offset < stream->receive_offset) {
        skip = stream->receive_offset - offset;
        if (skip.bytes() >= frame.data.size()) {
            if (frame.fin) {
                stream->final_size = end;
                stream->final_size_known = true;
                stream->fin_received = stream->receive_offset == stream->final_size;
            }
            return true;
        }
        offset = stream->receive_offset;
    }

    const byte_size new_bytes = frame.data.size() - skip;
    if (total_received_ > max_data_local_ || new_bytes > max_data_local_ - total_received_) {
        error = quic_connection_error::connection_flow_control;
        return false;
    }

    if (offset == stream->receive_offset) {
        stream->buffered_data.insert(stream->buffered_data.end(),
                                     frame.data.begin() + static_cast<ptrdiff_t>(skip.bytes()), frame.data.end());
        stream->receive_offset = end;
        stream->total_received += new_bytes;
        total_received_ += new_bytes;

        for (;;) {
            const auto it = stream->out_of_order_segments.find(stream->receive_offset);
            if (it == stream->out_of_order_segments.end()) {
                break;
            }
            stream->buffered_data.insert(stream->buffered_data.end(), it->second.begin(), it->second.end());
            stream->receive_offset += byte_size{it->second.size()};
            stream->out_of_order_segments.erase(it);
        }
        if (stream->final_size_known && stream->receive_offset == stream->final_size) {
            stream->fin_received = true;
        }
    } else {
        byte_vector data(frame.data.begin() + static_cast<ptrdiff_t>(skip.bytes()), frame.data.end());
        stream->out_of_order_segments[offset] = move(data);
        stream->total_received += new_bytes;
        total_received_ += new_bytes;
    }

    if (frame.fin) {
        stream->final_size = end;
        stream->final_size_known = true;
        if (stream->receive_offset == stream->final_size) {
            stream->fin_received = true;
        }
    }

    if (stream->fin_received) {
        if (stream->fin_sent || !stream->bidirectional) {
            stream->state = quic_stream_state::closed;
        } else {
            stream->state = quic_stream_state::half_closed_remote;
        }
    }
    return true;
}

bool quic_connection::read_stream(const uint64_t stream_id, byte_vector& output, bool& fin,
                                  quic_connection_error& error) {
    error = quic_connection_error::none;
    fin = false;
    const auto it = streams_.find(stream_id);
    if (it == streams_.end()) {
        error = quic_connection_error::invalid_stream;
        return false;
    }
    quic_stream& stream = it->second;
    output.swap(stream.buffered_data);
    stream.buffered_data.clear();
    fin = stream.fin_received && stream.receive_offset == stream.final_size;
    return !output.empty() || fin;
}

bool quic_connection::send_stream(const uint64_t stream_id, const byte_t* data, const size_t len, const bool fin,
                                  quic_frame& frame, quic_connection_error& error) {
    error = quic_connection_error::none;
    const auto it = streams_.find(stream_id);
    if (it == streams_.end()) {
        error = quic_connection_error::invalid_stream;
        return false;
    }
    quic_stream& stream = it->second;
    if (!stream.bidirectional && !stream.locally_initiated) {
        error = quic_connection_error::invalid_stream;
        return false;
    }
    if (stream.fin_sent || stream.state == quic_stream_state::closed) {
        error = quic_connection_error::stream_state;
        return false;
    }
    if (len > byte_size{quic_varint_max - stream.send_offset}.bytes() ||
        stream.send_offset + len > stream.max_send_data) {
        error = quic_connection_error::stream_flow_control;
        return false;
    }
    if (total_sent_ > max_data_remote_ || len > byte_size{max_data_remote_ - total_sent_}.bytes()) {
        error = quic_connection_error::connection_flow_control;
        return false;
    }

    frame = quic_frame{};
    frame.type = quic_frame_type::stream;
    frame.stream_id = stream_id;
    frame.offset = stream.send_offset;
    frame.has_offset = !stream.send_offset.is_zero();
    frame.has_length = true;
    frame.fin = fin;
    frame.data.assign(data, data + len);

    stream.send_offset += byte_size{len};
    stream.total_sent += byte_size{len};
    total_sent_ += byte_size{len};
    if (fin) {
        stream.fin_sent = true;
        if (stream.fin_received || !stream.bidirectional) {
            stream.state = quic_stream_state::closed;
        } else {
            stream.state = quic_stream_state::half_closed_local;
        }
    }
    return true;
}

bool quic_connection::receive_max_data(const byte_size maximum) noexcept {
    if (maximum < max_data_remote_) {
        return false;
    }
    max_data_remote_ = maximum;
    return true;
}

bool quic_connection::receive_max_stream_data(const uint64_t stream_id, const byte_size maximum,
                                              quic_connection_error& error) {
    error = quic_connection_error::none;
    const auto it = streams_.find(stream_id);
    if (it == streams_.end()) {
        error = quic_connection_error::invalid_stream;
        return false;
    }
    if (maximum < it->second.max_send_data) {
        error = quic_connection_error::frame_error;
        return false;
    }
    it->second.max_send_data = maximum;
    return true;
}

bool quic_connection::receive_max_streams(const bool bidirectional, const uint64_t maximum) noexcept {
    uint64_t& value = bidirectional ? max_streams_bidi_remote_ : max_streams_uni_remote_;
    if (maximum < value) {
        return false;
    }
    value = maximum;
    return true;
}

bool quic_connection::receive_reset_stream(const quic_frame& frame, quic_connection_error& error) {
    error = quic_connection_error::none;
    if (frame.type != quic_frame_type::reset_stream) {
        error = quic_connection_error::frame_error;
        return false;
    }
    quic_stream* stream = ensure_stream(frame.stream_id, error);
    if (stream == nullptr) {
        return false;
    }
    if (frame.final_size < stream->receive_offset) {
        error = quic_connection_error::final_size;
        return false;
    }
    stream->final_size = frame.final_size;
    stream->final_size_known = true;
    stream->fin_received = true;
    stream->out_of_order_segments.clear();
    stream->state = stream->fin_sent || !stream->bidirectional ? quic_stream_state::closed
                                                               : quic_stream_state::half_closed_remote;
    return true;
}

void quic_connection::on_packet_received(const quic_packet_space space, const uint64_t packet_number) {
    ack_for(space).receive(packet_number);
}

quic_frame quic_connection::make_ack(const quic_packet_space space) const { return ack_for(space).make_ack(); }

const quic_stream* quic_connection::find_stream(const uint64_t stream_id) const noexcept {
    const auto it = streams_.find(stream_id);
    return it == streams_.end() ? nullptr : &it->second;
}

quic_stream* quic_connection::find_stream(const uint64_t stream_id) noexcept {
    const auto it = streams_.find(stream_id);
    return it == streams_.end() ? nullptr : &it->second;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
