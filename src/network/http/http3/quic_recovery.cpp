#include <NeForce/network/http/http3/quic_recovery.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

void quic_rtt_estimator::update(const milliseconds sample) noexcept {
    latest_rtt = sample;
    if (!initialized) {
        min_rtt = sample;
        smoothed_rtt = sample;
        rttvar = sample / 2;
        initialized = true;
        return;
    }
    min_rtt = min(min_rtt, sample);
    const milliseconds adjusted = sample >= min_rtt ? sample : min_rtt;
    const milliseconds delta = adjusted > smoothed_rtt ? adjusted - smoothed_rtt : smoothed_rtt - adjusted;
    rttvar = (3 * rttvar + delta) / 4;
    smoothed_rtt = (7 * smoothed_rtt + adjusted) / 8;
}

milliseconds quic_rtt_estimator::pto(const milliseconds max_ack_delay) const noexcept {
    if (!initialized) {
        return milliseconds{1000000};
    }
    return smoothed_rtt + max<milliseconds>(4 * rttvar, milliseconds{1000}) + max_ack_delay;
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
    bytes_in_flight = bytes > bytes_in_flight ? 0 : bytes_in_flight - bytes;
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
    bytes_in_flight = bytes > bytes_in_flight ? 0 : bytes_in_flight - bytes;
    if (!in_recovery) {
        on_recovery_start();
    }
}

void quic_congestion_control::on_recovery_start() noexcept {
    in_recovery = true;
    ssthresh = cwnd / 2;
    cwnd = max<uint64_t>(2 * max_datagram_size, ssthresh);
}

void quic_loss_detector::on_packet_sent(const quic_sent_packet& packet) { sent_[packet.packet_number] = packet; }

void quic_loss_detector::on_ack(const uint64_t largest_acked, const milliseconds now, uint64_t& acked_bytes) {
    acked_bytes = 0;
    for (auto it = sent_.begin(); it != sent_.end();) {
        if (it->first <= largest_acked) {
            acked_bytes += it->second.size;
            if (it->first == largest_acked) {
                rtt.update(now > it->second.sent_time ? now - it->second.sent_time : 0);
            }
            it = sent_.erase(it);
        } else {
            ++it;
        }
    }
    if (!has_acked_ || largest_acked > largest_acked_) {
        largest_acked_ = largest_acked;
        has_acked_ = true;
    }
}

uint64_t quic_loss_detector::detect_lost(const milliseconds now, vector<quic_sent_packet>& lost) {
    uint64_t lost_bytes = 0;
    const milliseconds loss_delay = rtt.initialized ? (rtt.smoothed_rtt * time_threshold_multiplier) / 8 : 0;
    for (auto it = sent_.begin(); it != sent_.end();) {
        const bool packet_order_lost =
                has_acked_ && largest_acked_ > packet_threshold && it->first + packet_threshold <= largest_acked_;
        const bool time_lost = rtt.initialized && now >= it->second.sent_time + loss_delay;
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
