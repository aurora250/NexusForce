#ifndef NEFORCE_NETWORK_SSL_BACKEND_NATIVE_TLS_CRYPTO_HPP__
#define NEFORCE_NETWORK_SSL_BACKEND_NATIVE_TLS_CRYPTO_HPP__
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/utility/optional.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
NEFORCE_BEGIN_NAMESPACE__

NEFORCE_INLINE17 constexpr uint64_t tls_max_records_per_key = 1ULL << 24;

enum class tls_hash : uint8_t {
    sha256,
    sha384
};

NEFORCE_NODISCARD size_t tls_hash_size(tls_hash hash) noexcept;
NEFORCE_NODISCARD byte_vector tls_hash_digest(tls_hash hash, const_byte_view data);
NEFORCE_NODISCARD byte_vector tls_hmac(tls_hash hash, const_byte_view key, const_byte_view data);
NEFORCE_NODISCARD byte_vector tls_hkdf_extract(tls_hash hash, const_byte_view salt, const_byte_view ikm);
NEFORCE_NODISCARD byte_vector tls_hkdf_expand(tls_hash hash, const_byte_view prk, const_byte_view info, size_t length);
NEFORCE_NODISCARD byte_vector tls_hkdf_expand_label(tls_hash hash, const_byte_view secret, string_view label,
                                                    const_byte_view context, size_t length);
NEFORCE_NODISCARD byte_vector tls13_derive_secret(tls_hash hash, const_byte_view secret, string_view label,
                                                  const_byte_view transcript);
NEFORCE_NODISCARD byte_vector tls12_prf(tls_hash hash, const_byte_view secret, string_view label, const_byte_view seed,
                                        size_t length);

struct tls_traffic_keys {
    tls_cipher_suite suite{tls_cipher_suite::tls_aes_128_gcm_sha256};
    byte_vector key;
    byte_vector iv;
};

struct tls_extension {
    uint16_t type{0};
    const_byte_view value;
};

NEFORCE_NODISCARD optional<vector<tls_extension>> tls_parse_extensions(const_byte_view extensions);
NEFORCE_NODISCARD bool tls_find_extension(const vector<tls_extension>& extensions, uint16_t type,
                                          const_byte_view& value) noexcept;

NEFORCE_NODISCARD milliseconds tls_obfuscated_ticket_age(milliseconds age_add, milliseconds elapsed) noexcept;

NEFORCE_NODISCARD bool tls_ticket_age_valid(milliseconds obfuscated_age, milliseconds age_add, milliseconds expected,
                                            milliseconds window) noexcept;

class tls_record_layer {
public:
    void init(tls_version version, const tls_traffic_keys& keys, bool is_server);
    void reset() noexcept;

    NEFORCE_NODISCARD uint64_t sequence() const noexcept;
    void set_sequence(uint64_t sequence) noexcept;

    NEFORCE_NODISCARD byte_vector seal(tls_content_type type, const_byte_view plaintext);
    NEFORCE_NODISCARD optional<byte_vector> open(tls_content_type record, tls_content_type& type,
                                                 const_byte_view payload);

private:
    NEFORCE_NODISCARD byte_vector nonce() const;

    tls_traffic_keys keys_;
    tls_version version_{tls_version::tls_1_3};
    bool is_server_{false};
    uint64_t sequence_{0};
};

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_BACKEND_NATIVE_TLS_CRYPTO_HPP__
