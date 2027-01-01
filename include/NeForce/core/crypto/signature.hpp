#ifndef NEFORCE_CORE_CRYPTO_SIGNATURE_HPP__
#define NEFORCE_CORE_CRYPTO_SIGNATURE_HPP__

/**
 * @file signature.hpp
 * @brief 签名算法标识与元数据
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/crypto/digest.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @enum signature_algorithm
 * @brief 签名算法
 */
enum class signature_algorithm : uint16_t {
    rsa_pkcs1_sha256 = 0x0401,       ///< RSASSA-PKCS1-v1_5 + SHA-256
    rsa_pkcs1_sha384 = 0x0501,       ///< RSASSA-PKCS1-v1_5 + SHA-384
    rsa_pkcs1_sha512 = 0x0601,       ///< RSASSA-PKCS1-v1_5 + SHA-512
    ecdsa_secp256r1_sha256 = 0x0403, ///< ECDSA P-256 + SHA-256
    ecdsa_secp384r1_sha384 = 0x0503, ///< ECDSA P-384 + SHA-384
    ecdsa_secp521r1_sha512 = 0x0603, ///< ECDSA P-521 + SHA-512
    rsa_pss_rsae_sha256 = 0x0804,    ///< RSASSA-PSS + SHA-256
    rsa_pss_rsae_sha384 = 0x0805,    ///< RSASSA-PSS + SHA-384
    rsa_pss_rsae_sha512 = 0x0806,    ///< RSASSA-PSS + SHA-512
    ed25519 = 0x0807                 ///< Ed25519
};

/**
 * @struct signature_traits
 * @brief 签名算法元数据
 */
struct signature_traits {
    digest_algorithm digest; ///< 摘要算法
    bool requires_pss;       ///< 是否使用 RSASSA-PSS 填充
    bool is_ecdsa;           ///< 是否 ECDSA
    bool is_eddsa;           ///< 是否 EdDSA
};

/**
 * @brief 获取签名算法元数据
 * @param algorithm 签名算法
 * @return 元数据，未知枚举值返回 SHA-256 且各标志为 false
 */
NEFORCE_NODISCARD NEFORCE_API signature_traits signature_algorithm_traits(signature_algorithm algorithm) noexcept;

/**
 * @brief 获取签名算法名称
 * @param algorithm 签名算法
 * @return 小写 IANA 名称，未知枚举值返回 "unknown"
 */
NEFORCE_NODISCARD NEFORCE_API string_view signature_algorithm_name(signature_algorithm algorithm) noexcept;

/**
 * @brief 按名称查找签名算法
 * @param name 名称，大小写不敏感
 * @return 算法，未找到返回空
 */
NEFORCE_NODISCARD NEFORCE_API optional<signature_algorithm> signature_algorithm_from_name(string_view name);

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_SIGNATURE_HPP__
