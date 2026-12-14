#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_UDP_RECEIVE_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_UDP_RECEIVE_HPP__
#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/utility/byte_size.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__
NEFORCE_BEGIN_INNER__

constexpr size_t quic_udp_max_payload = 1472;
constexpr auto quic_crypto_max_reassembly = 64_KB;

constexpr bool quic_udp_payload_allowed(const size_t size) noexcept {
    return size != 0 && size <= quic_udp_max_payload;
}

inline bool quic_udp_idle_expired(const milliseconds elapsed, const milliseconds idle_timeout,
                                  const milliseconds application_pto) noexcept {
    return elapsed >= max(idle_timeout, milliseconds{application_pto.count() * 3});
}

class quic_crypto_reassembly {
public:
    NEFORCE_NODISCARD const byte_vector& contiguous() const noexcept { return contiguous_; }

    bool add(const uint64_t offset, const byte_vector& data) {
        if (data.empty()) {
            return true;
        }
        if (offset > quic_crypto_max_reassembly || data.size() > quic_crypto_max_reassembly - offset) {
            return false;
        }
        const auto start = static_cast<size_t>(offset);
        const auto end = start + data.size();
        if (end > sparse_.size()) {
            sparse_.resize(end);
            present_.resize(end, 0);
        }
        for (size_t pos = start; pos < end; ++pos) {
            if ((present_[pos] != 0U) && sparse_[pos] != data[pos - start]) {
                return false;
            }
            sparse_[pos] = data[pos - start];
            present_[pos] = 1;
        }
        auto prefix = contiguous_.size();
        while (prefix < present_.size() && present_[prefix] != 0U) {
            ++prefix;
        }
        if (prefix != contiguous_.size()) {
            contiguous_.insert(contiguous_.end(), sparse_.begin() + contiguous_.size(), sparse_.begin() + prefix);
        }
        return true;
    }

private:
    byte_vector sparse_;
    byte_vector present_;
    byte_vector contiguous_;
};

NEFORCE_END_INNER__
NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
