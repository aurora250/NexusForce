#ifndef NEFORCE_NETWORK_SSL_DTLS_RECORD_HPP__
#define NEFORCE_NETWORK_SSL_DTLS_RECORD_HPP__
#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
NEFORCE_BEGIN_NAMESPACE__

NEFORCE_INLINE17 constexpr uint16_t dtls12_version = 0xFEFD;
NEFORCE_INLINE17 constexpr size_t dtls_record_header_size = 13;
NEFORCE_INLINE17 constexpr auto dtls_max_record_size = 16_KB;
NEFORCE_INLINE17 constexpr auto dtls_max_ciphertext_size = dtls_max_record_size + 24;
NEFORCE_INLINE17 constexpr auto dtls_cookie_length = 32_B;
NEFORCE_INLINE17 constexpr auto dtls_replay_window_size = 256_B;
NEFORCE_INLINE17 constexpr size_t dtls_max_reassembly_messages = 32;
NEFORCE_INLINE17 constexpr auto dtls_max_reassembly_buffer = 1_MB;

struct dtls_record_header {
    tls_content_type type{tls_content_type::application_data};
    uint16_t version{dtls12_version};
    uint16_t epoch{0};
    uint64_t sequence{0};
    uint16_t length{0};
};

NEFORCE_NODISCARD optional<dtls_record_header> dtls_parse_record_header(const_byte_view record);
NEFORCE_NODISCARD byte_vector dtls_build_record_header(const dtls_record_header& header);

struct dtls_traffic_keys {
    tls_cipher_suite suite{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256};
    byte_vector key;
    byte_vector iv;
};

class dtls_replay_window {
public:
    void reset() noexcept;
    NEFORCE_NODISCARD bool is_fresh(uint64_t sequence) const noexcept;
    void mark(uint64_t sequence) noexcept;
    NEFORCE_NODISCARD bool accepts(uint64_t sequence) noexcept;

private:
    bool initialized_{false};
    uint64_t highest_{0};
    uint64_t bitmap_[(dtls_replay_window_size.bytes() + 63) / 64]{};
};

class dtls_record_layer {
public:
    void init_plaintext(uint16_t epoch);
    void init(uint16_t epoch, const dtls_traffic_keys& keys);
    void reset() noexcept;
    NEFORCE_NODISCARD uint16_t epoch() const noexcept;
    NEFORCE_NODISCARD bool secure() const noexcept;
    NEFORCE_NODISCARD uint64_t next_sequence() const noexcept;
    NEFORCE_NODISCARD size_t record_overhead() const noexcept;
    NEFORCE_NODISCARD byte_vector seal(tls_content_type type, const_byte_view plaintext);
    NEFORCE_NODISCARD optional<byte_vector> open(const dtls_record_header& header, const_byte_view record,
                                                 tls_content_type& type);

private:
    NEFORCE_NODISCARD static byte_vector explicit_nonce(uint16_t epoch, uint64_t sequence);
    NEFORCE_NODISCARD static byte_vector additional_data(uint16_t epoch, uint64_t sequence, tls_content_type type,
                                                         size_t plaintext_size);

    uint16_t epoch_{0};
    bool secure_{false};
    dtls_traffic_keys keys_;
    uint64_t sequence_{0};
    dtls_replay_window replay_;
};

struct dtls_handshake_message {
    uint8_t type{0};
    uint16_t sequence{0};
    byte_vector body;
};

NEFORCE_NODISCARD byte_vector dtls_serialize_handshake(uint8_t type, uint16_t sequence, const_byte_view body);
NEFORCE_NODISCARD byte_vector dtls_serialize_fragment(uint8_t type, uint16_t sequence, const_byte_view body,
                                                      size_t fragment_offset, size_t fragment_length);

class dtls_handshake_reassembler {
public:
    enum class feed_result {
        accepted,
        duplicate,
        invalid
    };

    void reset() noexcept;
    NEFORCE_NODISCARD feed_result feed(const_byte_view message);
    NEFORCE_NODISCARD optional<dtls_handshake_message> next();
    void discard_out_of_order() noexcept;
    NEFORCE_NODISCARD uint16_t next_sequence() const noexcept;
    NEFORCE_NODISCARD size_t buffered_bytes() const noexcept;

private:
    struct reassembly_entry {
        uint8_t type{0};
        uint16_t sequence{0};
        uint16_t length{0};
        size_t received{0};
        byte_vector body;
        byte_vector coverage;
    };

    vector<reassembly_entry> entries_;
    uint16_t next_sequence_{0};
    size_t buffered_bytes_{0};
};

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_DTLS_RECORD_HPP__
