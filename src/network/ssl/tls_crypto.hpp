#ifndef NEFORCE_NETWORK_SSL_BACKEND_NATIVE_TLS_CRYPTO_HPP__
#define NEFORCE_NETWORK_SSL_BACKEND_NATIVE_TLS_CRYPTO_HPP__
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/utility/optional.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
NEFORCE_BEGIN_NAMESPACE__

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

/**
 * @brief TLS 扩展
 */
struct tls_extension {
    uint16_t type{0};      ///< 扩展类型
    const_byte_view value; ///< 扩展数据
};

/**
 * @brief 严格解析扩展块
 * @param extensions 扩展块
 * @return 扩展项列表，长度越界、尾随字节或重复扩展类型时返回空
 */
NEFORCE_NODISCARD optional<vector<tls_extension>> tls_parse_extensions(const_byte_view extensions);

/**
 * @brief 在已解析扩展中查找指定类型
 * @param extensions 扩展项列表
 * @param type 扩展类型
 * @param value 输出扩展数据
 * @return 找到返回 true
 */
NEFORCE_NODISCARD bool tls_find_extension(const vector<tls_extension>& extensions, uint16_t type,
                                          const_byte_view& value) noexcept;

/**
 * @brief 计算 RFC 8446 obfuscated_ticket_age
 * @param age_add 票据 age_add
 * @param elapsed 自接收到票据起的毫秒数，负数按 0 处理
 * @return 混淆后的 32 位票据年龄
 */
NEFORCE_NODISCARD uint32_t tls_obfuscated_ticket_age(uint32_t age_add, milliseconds elapsed) noexcept;

/**
 * @brief 校验 obfuscated_ticket_age 是否落在合理窗口内
 * @param obfuscated_age 客户端上报的混淆年龄
 * @param age_add 票据 age_add
 * @param expected 服务端计算的票据年龄
 * @param window 允许的偏差窗口
 * @return 偏差在窗口内返回 true
 */
NEFORCE_NODISCARD bool tls_ticket_age_valid(uint32_t obfuscated_age, uint32_t age_add, milliseconds expected,
                                            milliseconds window) noexcept;

class tls_record_layer {
public:
    void init(tls_version version, const tls_traffic_keys& keys, bool is_server);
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
