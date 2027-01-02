#ifndef NEFORCE_CORE_HASH_HMAC_HPP__
#define NEFORCE_CORE_HASH_HMAC_HPP__

/**
 * @file hmac.hpp
 * @brief HMAC 基于密钥的消息认证码实现
 *
 * 此文件提供了基于哈希函数的消息认证码 HMAC 的通用实现，
 * 支持 MD5、SHA-1、SHA-256、SHA-384 与 SHA-512 作为底层哈希算法。
 */

#include "NeForce/core/string/string.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup HashCrypto
 * @{
 */

/**
 * @defgroup HMAC HMAC
 * @brief 基于密钥的哈希消息认证码实现
 *
 * @section standards 遵循的国际标准
 * - **IETF RFC 2104**：HMAC: Keyed-Hashing for Message Authentication
 *   https://www.rfc-editor.org/rfc/rfc2104.html
 * - **NIST FIPS PUB 198-1**：The Keyed-Hash Message Authentication Code (HMAC)
 *   https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.198-1.pdf
 *
 * @note 本实现不构成 FIPS 140-3、CAVP/ACVP 或 CMVP 验证/认证声明
 * @{
 */

/**
 * @enum hmac_algorithm
 * @brief HMAC 所使用的底层哈希算法
 */
enum class hmac_algorithm : uint8_t {
    md5,    ///< MD5，分组 64 字节，输出 16 字节
    sha1,   ///< SHA-1，分组 64 字节，输出 20 字节
    sha256, ///< SHA-256，分组 64 字节，输出 32 字节
    sha384, ///< SHA-384，分组 128 字节，输出 48 字节
    sha512  ///< SHA-512，分组 128 字节，输出 64 字节
};

/**
 * @class HMAC
 * @brief HMAC 消息认证码计算器
 * @warning MD5 与 SHA-1 已被证明存在密码学弱点，仅应用于兼容历史协议的场景
 */
class NEFORCE_API HMAC {
public:
    /**
     * @brief 计算 HMAC
     * @param algorithm 底层哈希算法
     * @param key 共享密钥，长度不受限制
     * @param data 待认证数据，允许为空
     * @return 长度等于所选哈希算法摘要长度的认证码
     */
    NEFORCE_NODISCARD static byte_vector hash(hmac_algorithm algorithm, const_byte_view key, const_byte_view data);
};

/** @} */ // HMAC
/** @} */ // HashCrypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_HASH_HMAC_HPP__
