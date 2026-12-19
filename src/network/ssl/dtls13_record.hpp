#ifndef NEFORCE_NETWORK_SSL_DTLS13_RECORD_HPP__
#define NEFORCE_NETWORK_SSL_DTLS13_RECORD_HPP__
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/memory_view.hpp>
#include <NeForce/core/utility/optional.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include "dtls_record.hpp"
NEFORCE_BEGIN_NAMESPACE__

NEFORCE_INLINE17 constexpr uint16_t dtls13_wire_version = 0xFEFC;
NEFORCE_INLINE17 constexpr uint16_t dtls13_legacy_version = 0xFEFD;
NEFORCE_INLINE17 constexpr uint8_t dtls13_content_type_ack = 26;
NEFORCE_INLINE17 constexpr size_t dtls13_tag_size = 16;
NEFORCE_INLINE17 constexpr size_t dtls13_max_plaintext = 16384;
NEFORCE_INLINE17 constexpr size_t dtls13_header_min_size = 3;

struct dtls13_record_number {
    uint64_t epoch{0};
    uint64_t sequence{0};
};

struct dtls13_unified_header {
    uint8_t flags{0};
    uint64_t epoch{0};
    uint64_t sequence{0};
    uint16_t length{0};
    size_t header_size{0};
    bool sequence_16{false};
    bool has_length{false};
};

class dtls13_record_layer {
public:
    void init(uint64_t epoch, tls_cipher_suite suite, const_byte_view traffic_secret, const_byte_view key,
              const_byte_view iv);
    NEFORCE_NODISCARD bool rekey(const_byte_view traffic_secret);
    void reset() noexcept;
    NEFORCE_NODISCARD uint64_t epoch() const noexcept;
    NEFORCE_NODISCARD uint64_t next_sequence() const noexcept;
    NEFORCE_NODISCARD byte_vector seal(tls_content_type inner_type, const_byte_view content);
    NEFORCE_NODISCARD optional<byte_vector> open(const_byte_view datagram, size_t& consumed,
                                                 tls_content_type& inner_type, uint64_t* record_number = nullptr);

    NEFORCE_NODISCARD static byte_vector serialize_ack(const vector<dtls13_record_number>& numbers);
    NEFORCE_NODISCARD static optional<vector<dtls13_record_number>> parse_ack(const_byte_view body);

private:
    NEFORCE_NODISCARD byte_vector mask_for(const_byte_view sample) const;
    NEFORCE_NODISCARD optional<size_t> parse_header(const_byte_view datagram, dtls13_unified_header& header) const;

    uint64_t epoch_{0};
    bool initialized_{false};
    tls_cipher_suite suite_{tls_cipher_suite::tls_aes_128_gcm_sha256};
    byte_vector traffic_secret_;
    byte_vector key_;
    byte_vector iv_;
    byte_vector sn_key_;
    uint64_t sequence_{0};
    uint64_t highest_{0};
    bool received_any_{false};
    dtls_replay_window replay_;
};

NEFORCE_NODISCARD byte_vector dtls13_seal_plaintext(tls_content_type type, uint16_t epoch, uint64_t sequence,
                                                    const_byte_view payload);
NEFORCE_NODISCARD optional<size_t> dtls13_open_plaintext(const_byte_view datagram, size_t& consumed,
                                                         tls_content_type& type, uint16_t& epoch, uint64_t& sequence,
                                                         byte_vector& payload);

NEFORCE_NODISCARD byte_vector dtls13_update_traffic_secret(tls_cipher_suite suite, const_byte_view traffic_secret);
NEFORCE_NODISCARD bool dtls13_parse_key_update(const_byte_view body, uint8_t& request_update);

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_DTLS13_RECORD_HPP__
