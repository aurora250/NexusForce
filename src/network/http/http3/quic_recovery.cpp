#include <NeForce/network/http/http3/quic_protocol.hpp>
#include "quic_recovery.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    bool acked_by_ranges(const uint64_t packet_number, const vector<quic_ack_range>& ranges) {
        for (const quic_ack_range& range: ranges) {
            if (packet_number >= range.smallest && packet_number <= range.largest) {
                return true;
            }
        }
        return false;
    }
} // namespace


void quic_rtt_estimator::update(const milliseconds sample) noexcept { update(sample, milliseconds{0}); }

void quic_rtt_estimator::update(const milliseconds sample, const milliseconds ack_delay) noexcept {
    latest_rtt = sample;
    if (!initialized) {
        min_rtt = sample;
        smoothed_rtt = sample;
        rttvar = sample / 2;
        initialized = true;
        return;
    }
    min_rtt = min(min_rtt, sample);
    milliseconds adjusted = sample;
    if (ack_delay > milliseconds{0}) {
        adjusted = sample > ack_delay ? sample - ack_delay : milliseconds{0};
        adjusted = max(adjusted, min_rtt);
    }
    const milliseconds delta = adjusted > smoothed_rtt ? adjusted - smoothed_rtt : smoothed_rtt - adjusted;
    rttvar = (3 * rttvar + delta) / 4;
    smoothed_rtt = (7 * smoothed_rtt + adjusted) / 8;
}

milliseconds quic_rtt_estimator::pto(const milliseconds max_ack_delay) const noexcept {
    if (!initialized) {
        return milliseconds{333} + max_ack_delay;
    }
    return smoothed_rtt + max<milliseconds>(4 * rttvar, milliseconds{1}) + max_ack_delay;
}

uint64_t quic_congestion_control::available() const noexcept {
    return cwnd > bytes_in_flight ? cwnd - bytes_in_flight : 0;
}

bool quic_congestion_control::on_packet_sent(const uint64_t bytes) noexcept {
    if (bytes > available()) {
        return false;
    }
    bytes_in_flight += bytes;
    return true;
}

void quic_congestion_control::on_packet_acked(const uint64_t bytes) noexcept {
    on_packet_acked(bytes, milliseconds{0}, recovery_start_time);
}

void quic_congestion_control::on_packet_acked(const uint64_t bytes, const milliseconds sent_time,
                                              const milliseconds /*now*/) noexcept {
    bytes_in_flight = bytes > bytes_in_flight ? 0 : bytes_in_flight - bytes;
    if (in_recovery && sent_time > recovery_start_time) {
        in_recovery = false;
    }
    if (in_recovery) {
        return;
    }
    if (cwnd < ssthresh) {
        cwnd += bytes;
    } else {
        cwnd += max<uint64_t>(1, max_datagram_size * bytes / cwnd);
    }
}

void quic_congestion_control::on_packet_lost(const uint64_t bytes) noexcept {
    on_packet_lost(bytes, recovery_start_time);
}

void quic_congestion_control::on_packet_lost(const uint64_t bytes, const milliseconds now) noexcept {
    bytes_in_flight = bytes > bytes_in_flight ? 0 : bytes_in_flight - bytes;
    if (!in_recovery) {
        on_recovery_start(now);
    }
}

void quic_congestion_control::on_recovery_start() noexcept { on_recovery_start(recovery_start_time); }

void quic_congestion_control::on_recovery_start(const milliseconds now) noexcept {
    in_recovery = true;
    recovery_start_time = now;
    ssthresh = cwnd / 2;
    cwnd = max<uint64_t>(2 * max_datagram_size, ssthresh);
}

void quic_congestion_control::on_persistent_congestion(const milliseconds now) noexcept {
    in_recovery = false;
    recovery_start_time = now;
    ssthresh = max<uint64_t>(2 * max_datagram_size, cwnd / 2);
    cwnd = 2 * max_datagram_size;
}

void quic_loss_detector::on_packet_sent(const quic_sent_packet& packet) { sent_[packet.packet_number] = packet; }

void quic_loss_detector::on_ack(const uint64_t largest_acked, const milliseconds now, uint64_t& acked_bytes) {
    vector<quic_ack_range> ranges;
    quic_ack_range range;
    range.largest = largest_acked;
    ranges.push_back(range);
    on_ack(ranges, now, milliseconds{0}, acked_bytes);
}

void quic_loss_detector::on_ack(const vector<quic_ack_range>& ranges, const milliseconds now,
                                const milliseconds ack_delay, uint64_t& acked_bytes) {
    acked_bytes = 0;
    uint64_t largest_acked = 0;
    bool has_largest = false;
    milliseconds largest_sent_time{0};
    for (auto it = sent_.begin(); it != sent_.end();) {
        if (acked_by_ranges(it->first, ranges)) {
            acked_bytes += it->second.size;
            if (!has_largest || it->first >= largest_acked) {
                largest_acked = it->first;
                largest_sent_time = it->second.sent_time;
                has_largest = true;
            }
            it = sent_.erase(it);
        } else {
            ++it;
        }
    }
    if (has_largest) {
        const milliseconds sample = now > largest_sent_time ? now - largest_sent_time : milliseconds{0};
        rtt.update(sample, ack_delay);
        if (!has_acked_ || largest_acked > largest_acked_) {
            largest_acked_ = largest_acked;
            has_acked_ = true;
        }
    }
}

uint64_t quic_loss_detector::detect_lost(const milliseconds now, vector<quic_sent_packet>& lost) {
    uint64_t lost_bytes = 0;
    const milliseconds loss_delay =
            rtt.initialized ? max<milliseconds>((max(rtt.latest_rtt, rtt.smoothed_rtt) * time_threshold_multiplier) / 8,
                                                milliseconds{1})
                            : milliseconds{0};
    for (auto it = sent_.begin(); it != sent_.end();) {
        const bool packet_order_lost =
                has_acked_ && largest_acked_ >= it->first && largest_acked_ - it->first >= packet_threshold;
        const bool time_lost = has_acked_ && it->first <= largest_acked_ && rtt.initialized &&
                               now >= it->second.sent_time + loss_delay;
        if (packet_order_lost || time_lost) {
            lost.push_back(it->second);
            lost_bytes += it->second.size;
            recovery_start_time_ = max(it->second.sent_time, recovery_start_time_);
            it = sent_.erase(it);
        } else {
            ++it;
        }
    }
    return lost_bytes;
}

milliseconds quic_loss_detector::pto(const milliseconds max_ack_delay) const noexcept { return rtt.pto(max_ack_delay); }

bool quic_path_manager::begin_validation(const uint64_t path_id, const byte_t challenge[8]) {
    path value;
    value.state = quic_path_state::validating;
    memory_copy(value.challenge, challenge, 8);
    paths_[path_id] = value;
    return true;
}

bool quic_path_manager::on_path_response(const uint64_t path_id, const byte_t response[8]) {
    const auto it = paths_.find(path_id);
    if (it == paths_.end() || it->second.state != quic_path_state::validating) {
        return false;
    }
    if (memory_compare(it->second.challenge, response, 8) != 0) {
        it->second.state = quic_path_state::failed;
        return false;
    }
    it->second.state = quic_path_state::validated;
    return true;
}

bool quic_path_manager::migrate(const uint64_t path_id) {
    const auto it = paths_.find(path_id);
    if (it == paths_.end() || it->second.state != quic_path_state::validated) {
        return false;
    }
    active_path_ = path_id;
    return true;
}

quic_path_state quic_path_manager::state(const uint64_t path_id) const noexcept {
    const auto it = paths_.find(path_id);
    return it == paths_.end() ? quic_path_state::failed : it->second.state;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
