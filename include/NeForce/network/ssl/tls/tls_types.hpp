#ifndef NEFORCE_NETWORK_SSL_TLS_TLS_TYPES_HPP__
#define NEFORCE_NETWORK_SSL_TLS_TLS_TYPES_HPP__

/**
 * @file tls_types.hpp
 * @brief TLS 协议常量、套件与版本映射
 */

#include "NeForce/core/string/string.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SSL SSL/TLS
 * @{
 */

/**
 * @enum tls_version
 * @brief TLS 协议版本
 */
enum class tls_version : uint16_t {
    tls_1_2 = 0x0303, ///< TLS 1.2
    tls_1_3 = 0x0304  ///< TLS 1.3
};

/**
 * @enum ssl_revocation_policy
 * @brief 证书吊销校验策略
 */
enum class ssl_revocation_policy : uint8_t {
    best_effort, ///< 忽略无法验证或已过期的吊销信息
    strict,      ///< 校验已提供的吊销信息，缺失吊销信息时仍允许握手
    required     ///< 叶子证书必须具备可验证的有效吊销信息，否则握手失败或回退，显式信任锚豁免
};

/**
 * @enum tls_content_type
 * @brief TLS 记录内容类型
 */
enum class tls_content_type : uint8_t {
    change_cipher_spec = 20, ///< 变更密码规格
    alert = 21,              ///< 告警
    handshake = 22,          ///< 握手
    application_data = 23    ///< 应用数据
};

/**
 * @enum tls_alert
 * @brief TLS 告警描述
 */
enum class tls_alert : uint8_t {
    close_notify = 0,                      ///< 正常关闭
    unexpected_message = 10,               ///< 意外的消息
    bad_record_mac = 20,                   ///< 记录认证失败
    record_overflow = 22,                  ///< 记录超长
    handshake_failure = 40,                ///< 握手失败
    bad_certificate = 42,                  ///< 证书非法
    unsupported_certificate = 43,          ///< 不支持的证书
    certificate_revoked = 44,              ///< 证书已吊销
    certificate_expired = 45,              ///< 证书已过期
    certificate_unknown = 46,              ///< 未知证书错误
    illegal_parameter = 47,                ///< 非法参数
    unknown_ca = 48,                       ///< 未知 CA
    access_denied = 49,                    ///< 访问被拒绝
    decode_error = 50,                     ///< 解码错误
    decrypt_error = 51,                    ///< 解密错误
    protocol_version = 70,                 ///< 协议版本不支持
    insufficient_security = 71,            ///< 安全性不足
    internal_error = 80,                   ///< 内部错误
    inappropriate_fallback = 86,           ///< 不适当的降级
    user_canceled = 90,                    ///< 用户取消
    no_renegotiation = 100,                ///< 不允许重协商
    missing_extension = 109,               ///< 缺少扩展
    unsupported_extension = 110,           ///< 不支持的扩展
    unrecognized_name = 112,               ///< 无法识别的名称
    bad_certificate_status_response = 113, ///< 证书状态响应非法
    unknown_psk_identity = 115,            ///< 未知 PSK 身份
    certificate_required = 116,            ///< 需要客户端证书
    no_application_protocol = 120          ///< 无匹配的 ALPN 协议
};

/**
 * @enum tls_cipher_suite
 * @brief 原生后端支持的密码套件
 */
enum class tls_cipher_suite : uint16_t {
    tls_aes_128_gcm_sha256 = 0x1301,                  ///< TLS 1.3 AES-128-GCM-SHA256
    tls_aes_256_gcm_sha384 = 0x1302,                  ///< TLS 1.3 AES-256-GCM-SHA384
    tls_chacha20_poly1305_sha256 = 0x1303,            ///< TLS 1.3 ChaCha20-Poly1305-SHA256
    tls_ecdhe_ecdsa_aes_128_gcm_sha256 = 0xC02B,      ///< TLS 1.2 ECDHE-ECDSA-AES128-GCM-SHA256
    tls_ecdhe_ecdsa_aes_256_gcm_sha384 = 0xC02C,      ///< TLS 1.2 ECDHE-ECDSA-AES256-GCM-SHA384
    tls_ecdhe_rsa_aes_128_gcm_sha256 = 0xC02F,        ///< TLS 1.2 ECDHE-RSA-AES128-GCM-SHA256
    tls_ecdhe_rsa_aes_256_gcm_sha384 = 0xC030,        ///< TLS 1.2 ECDHE-RSA-AES256-GCM-SHA384
    tls_ecdhe_rsa_chacha20_poly1305_sha256 = 0xCCA8,  ///< TLS 1.2 ECDHE-RSA-CHACHA20-POLY1305
    tls_ecdhe_ecdsa_chacha20_poly1305_sha256 = 0xCCA9 ///< TLS 1.2 ECDHE-ECDSA-CHACHA20-POLY1305
};

/**
 * @enum tls_key_exchange
 * @brief 密钥交换组
 */
enum class tls_key_exchange : uint8_t {
    x25519,    ///< X25519
    secp256r1, ///< P-256
    secp384r1, ///< P-384
    secp521r1  ///< P-521
};

/**
 * @struct tls_cipher_traits
 * @brief 密码套件参数
 */
struct tls_cipher_traits {
    tls_version version{tls_version::tls_1_2}; ///< 所属协议版本
    bool forward_secret{false};                ///< 是否具备前向安全性
    size_t key_length{0};                      ///< AEAD 密钥长度
    size_t iv_length{0};                       ///< AEAD IV/nonce 长度
    size_t tag_length{0};                      ///< 认证标签长度
};


/**
 * @brief 获取密码套件参数
 * @param suite 密码套件
 * @return 套件参数，未知套件返回零长度参数
 */
NEFORCE_NODISCARD NEFORCE_API tls_cipher_traits cipher_traits(tls_cipher_suite suite) noexcept;

/**
 * @brief 获取密码套件的 IANA 名称
 * @param suite 密码套件
 * @return 套件名称，未知套件返回 "UNKNOWN"
 */
NEFORCE_NODISCARD NEFORCE_API string_view cipher_suite_name(tls_cipher_suite suite) noexcept;

/**
 * @brief 从名称解析密码套件
 * @param name 套件名称
 * @return 解析成功返回套件，未知返回空
 */
NEFORCE_NODISCARD NEFORCE_API optional<tls_cipher_suite> cipher_suite_from_name(string_view name);

/**
 * @brief 获取协议版本名称
 * @param version 协议版本
 * @return 形如 "TLSv1.3" 的名称，未知版本返回 "UNKNOWN"
 */
NEFORCE_NODISCARD NEFORCE_API string_view tls_version_name(tls_version version) noexcept;

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_TLS_TLS_TYPES_HPP__
