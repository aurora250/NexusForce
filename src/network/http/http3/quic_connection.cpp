#include "quic_connection.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr size_t max_ack_ranges = 64;

    void reassemble_stream(quic_stream& stream, const quic_frame& frame, const byte_size end) {
        byte_size offset = max(frame.offset, stream.receive_offset);
        if (offset >= end) {
            return;
        }

        auto& segments = stream.out_of_order_segments;
        auto next = segments.lower_bound(offset);
        if (next != segments.begin()) {
            auto previous = next;
            --previous;
            offset = max(offset, previous->first + previous->second.size());
        }

        // Keep previously received bytes and copy only the gaps between buffered segments.
        while (offset < end) {
            if (next != segments.end() && next->first == offset) {
                offset += byte_size{next->second.size()};
                ++next;
                continue;
            }
            const byte_size gap_end = next == segments.end() ? end : min(end, next->first);
            const auto first = frame.data.begin() + static_cast<ptrdiff_t>((offset - frame.offset).bytes());
            const auto last = frame.data.begin() + static_cast<ptrdiff_t>((gap_end - frame.offset).bytes());
            if (offset == stream.receive_offset) {
                stream.buffered_data.insert(stream.buffered_data.end(), first, last);
                stream.receive_offset = gap_end;
            } else {
                segments.emplace(offset, byte_vector(first, last));
            }
            offset = gap_end;
        }

        while (!segments.empty() && segments.begin()->first == stream.receive_offset) {
            const auto first = segments.begin();
            stream.buffered_data.insert(stream.buffered_data.end(), first->second.begin(), first->second.end());
            stream.receive_offset += byte_size{first->second.size()};
            segments.erase(first);
        }
    }
} // namespace


void quic_ack_tracker::receive(const uint64_t packet_number) {
    largest_ = has_packet_ ? max(largest_, packet_number) : packet_number;
    has_packet_ = true;
    size_t index = 0;
    while (index < ranges_.size() && packet_number < ranges_[index].smallest &&
           ranges_[index].smallest - packet_number > 1) {
        ++index;
    }
    if (index == ranges_.size() ||
        (packet_number > ranges_[index].largest && packet_number - ranges_[index].largest > 1)) {
        if (index < max_ack_ranges) {
            ranges_.insert(ranges_.begin() + static_cast<ptrdiff_t>(index),
                           quic_ack_range{packet_number, packet_number});
            if (ranges_.size() > max_ack_ranges) {
                ranges_.pop_back();
            }
        }
        return;
    }
    auto& range = ranges_[index];
    range.largest = max(range.largest, packet_number);
    range.smallest = min(range.smallest, packet_number);
    if (index + 1 < ranges_.size() && range.smallest - ranges_[index + 1].largest == 1) {
        range.smallest = ranges_[index + 1].smallest;
        ranges_.erase(ranges_.begin() + static_cast<ptrdiff_t>(index + 1));
    }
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
max_data_local_(min(initial_max_data, byte_size{quic_varint_max})),
max_data_remote_(max_data_local_),
max_stream_data_local_(min(initial_max_stream_data, byte_size{quic_varint_max})),
max_stream_data_bidi_local_remote_(max_stream_data_local_),
max_stream_data_bidi_remote_remote_(max_stream_data_local_),
max_stream_data_uni_remote_(max_stream_data_local_),
max_streams_local_(initial_max_streams),
max_streams_bidi_local_(initial_max_streams),
max_streams_uni_local_(initial_max_streams),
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
    stream.max_send_data = initial_send_limit(bidirectional, true);
    stream.max_receive_data = max_stream_data_local_;
    streams_[stream_id] = move(stream);
    return true;
}

quic_stream* quic_connection::ensure_stream(const uint64_t stream_id, quic_connection_error& error) {
    if (stream_id > quic_varint_max) {
        error = quic_connection_error::frame_error;
        return nullptr;
    }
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
    const uint64_t stream_index = stream_id / 4;
    if (bidirectional ? stream_index >= max_streams_bidi_local_ : stream_index >= max_streams_uni_local_) {
        error = quic_connection_error::stream_limit;
        return nullptr;
    }

    quic_stream stream;
    stream.stream_id = stream_id;
    stream.state = quic_stream_state::open;
    stream.bidirectional = bidirectional;
    stream.locally_initiated = false;
    stream.max_send_data = initial_send_limit(bidirectional, false);
    stream.max_receive_data = max_stream_data_local_;
    streams_[stream_id] = move(stream);
    if (bidirectional && stream_id + 4 > next_remote_bidi_) {
        next_remote_bidi_ = stream_id + 4;
    }
    return &streams_[stream_id];
}

bool quic_connection::validate_receive_end(const quic_stream& stream, const byte_size end, const bool final,
                                           quic_connection_error& error) const noexcept {
    if ((stream.final_size_known && (end > stream.final_size || (final && end != stream.final_size))) ||
        (final && end < stream.total_received)) {
        error = quic_connection_error::final_size;
        return false;
    }
    if (end > stream.max_receive_data) {
        error = quic_connection_error::stream_flow_control;
        return false;
    }
    if (end > stream.total_received && end - stream.total_received > max_data_local_ - total_received_) {
        error = quic_connection_error::connection_flow_control;
        return false;
    }
    return true;
}

void quic_connection::account_receive_end(quic_stream& stream, const byte_size end) noexcept {
    if (end > stream.total_received) {
        total_received_ += end - stream.total_received;
        stream.total_received = end;
    }
}

bool quic_connection::receive_stream(const quic_frame& frame, quic_connection_error& error) {
    error = quic_connection_error::none;
    if (frame.type != quic_frame_type::stream || frame.offset.bytes() > quic_varint_max ||
        frame.data.size() > quic_varint_max - frame.offset.bytes()) {
        error = quic_connection_error::frame_error;
        return false;
    }
    quic_stream* stream = ensure_stream(frame.stream_id, error);
    if (stream == nullptr) {
        if (error == quic_connection_error::invalid_stream && is_reclaimed_bidirectional_stream(frame.stream_id)) {
            error = quic_connection_error::none;
            return true;
        }
        return false;
    }
    if (!stream->bidirectional && stream->locally_initiated) {
        error = quic_connection_error::invalid_stream;
        return false;
    }
    const byte_size end = frame.offset + frame.data.size();
    if (!validate_receive_end(*stream, end, frame.fin, error)) {
        return false;
    }
    if (stream->reset_received_) {
        return true;
    }

    if (!stream->discard_receive_) {
        reassemble_stream(*stream, frame, end);
    }
    account_receive_end(*stream, end);
    if (frame.fin) {
        stream->final_size = end;
        stream->final_size_known = true;
    }

    if (stream->final_size_known && (stream->discard_receive_ || stream->receive_offset == stream->final_size)) {
        stream->fin_received = true;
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
    fin = !stream.reset_received_ && !stream.fin_delivered_ && stream.fin_received &&
          stream.receive_offset == stream.final_size;
    stream.fin_delivered_ = stream.fin_delivered_ || fin;
    return !output.empty() || fin;
}

bool quic_connection::extend_receive_credit(const uint64_t stream_id, const byte_size consumed,
                                            quic_frame& connection_credit, quic_frame& stream_credit) noexcept {
    auto* stream = find_stream(stream_id);
    if (&connection_credit == &stream_credit || stream == nullptr || consumed.is_zero()) {
        return false;
    }
    const auto read = stream->receive_offset - stream->buffered_data.size();
    if (consumed > read - stream->receive_consumed_) {
        return false;
    }
    stream->receive_consumed_ += consumed;

    const byte_size ceiling{quic_varint_max};
    const auto connection_delta = min(consumed, ceiling - max_data_local_);
    const auto stream_delta = min(consumed, ceiling - stream->max_receive_data);
    if (connection_delta.is_zero() && stream_delta.is_zero()) {
        return false;
    }

    connection_credit = quic_frame{};
    stream_credit = quic_frame{};
    if (!connection_delta.is_zero()) {
        max_data_local_ += connection_delta;
        connection_credit.type = quic_frame_type::max_data;
        connection_credit.maximum_data = max_data_local_.bytes();
    }
    if (!stream_delta.is_zero()) {
        stream->max_receive_data += stream_delta;
        stream_credit.type = quic_frame_type::max_stream_data;
        stream_credit.stream_id = stream_id;
        stream_credit.maximum_stream_data = stream->max_receive_data.bytes();
    }
    return true;
}

bool quic_connection::set_initial_peer_credit(const quic_transport_parameters& parameters) noexcept {
    constexpr uint64_t stream_count_limit = quic_varint_max / 4 + 1;
    if (initial_peer_credit_set_ || !streams_.empty() || parameters.initial_max_data > quic_varint_max ||
        parameters.initial_max_stream_data_bidi_local > quic_varint_max ||
        parameters.initial_max_stream_data_bidi_remote > quic_varint_max ||
        parameters.initial_max_stream_data_uni > quic_varint_max ||
        parameters.initial_max_streams_bidi > stream_count_limit ||
        parameters.initial_max_streams_uni > stream_count_limit) {
        return false;
    }
    max_data_remote_ = parameters.initial_max_data;
    max_stream_data_bidi_local_remote_ = parameters.initial_max_stream_data_bidi_remote;
    max_stream_data_bidi_remote_remote_ = parameters.initial_max_stream_data_bidi_local;
    max_stream_data_uni_remote_ = parameters.initial_max_stream_data_uni;
    max_streams_bidi_remote_ = parameters.initial_max_streams_bidi;
    max_streams_uni_remote_ = parameters.initial_max_streams_uni;
    initial_peer_credit_set_ = true;
    return true;
}

byte_size quic_connection::initial_send_limit(const bool bidirectional, const bool locally_initiated) const noexcept {
    if (!bidirectional) {
        return locally_initiated ? max_stream_data_uni_remote_ : byte_size{};
    }
    return locally_initiated ? max_stream_data_bidi_local_remote_ : max_stream_data_bidi_remote_remote_;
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
    if (len > quic_varint_max - stream.send_offset || stream.send_offset + len > stream.max_send_data) {
        error = quic_connection_error::stream_flow_control;
        return false;
    }
    if (total_sent_ > max_data_remote_ || len > max_data_remote_ - total_sent_) {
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
    byte_size& value = bidirectional ? max_streams_bidi_remote_ : max_streams_uni_remote_;
    if (maximum < value) {
        return false;
    }
    value = byte_size{maximum};
    return true;
}

bool quic_connection::is_reclaimed_bidirectional_stream(const uint64_t stream_id) const noexcept {
    if (!is_bidirectional_stream(stream_id) || streams_.find(stream_id) != streams_.end()) {
        return false;
    }
    return stream_id < (is_local_stream(stream_id) ? next_bidi_ : next_remote_bidi_);
}

bool quic_connection::reclaim_closed_streams(uint64_t& bidirectional_limit, uint64_t& unidirectional_limit,
                                             const function<bool(uint64_t)>& keep) {
    bidirectional_limit = 0;
    unidirectional_limit = 0;
    uint64_t reclaimed_bidi = 0;
    uint64_t reclaimed_uni = 0;
    for (auto it = streams_.begin(); it != streams_.end();) {
        const quic_stream& stream = it->second;
        if (stream.state != quic_stream_state::closed || !stream.buffered_data.empty() ||
            !stream.out_of_order_segments.empty()) {
            ++it;
            continue;
        }
        if (keep && keep(it->first)) {
            // The peer may still need retransmissions or queued writes for this stream.
            ++it;
            continue;
        }
        if (!is_local_stream(it->first)) {
            if (is_bidirectional_stream(it->first)) {
                ++reclaimed_bidi;
            } else {
                ++reclaimed_uni;
            }
        }
        it = streams_.erase(it);
    }
    if (reclaimed_bidi != 0) {
        max_streams_bidi_local_ = min<uint64_t>(max_streams_bidi_local_ + reclaimed_bidi, quic_max_stream_count);
        bidirectional_limit = max_streams_bidi_local_;
    }
    if (reclaimed_uni != 0) {
        max_streams_uni_local_ = min<uint64_t>(max_streams_uni_local_ + reclaimed_uni, quic_max_stream_count);
        unidirectional_limit = max_streams_uni_local_;
    }
    return reclaimed_bidi != 0 || reclaimed_uni != 0;
}

bool quic_connection::receive_reset_stream(const quic_frame& frame, quic_connection_error& error) {
    error = quic_connection_error::none;
    if (frame.type != quic_frame_type::reset_stream || frame.final_size.bytes() > quic_varint_max) {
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
    if (!validate_receive_end(*stream, frame.final_size, true, error)) {
        return false;
    }
    account_receive_end(*stream, frame.final_size);
    stream->final_size = frame.final_size;
    stream->final_size_known = true;
    if (stream->fin_received) {
        return true;
    }
    stream->reset_received_ = true;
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
