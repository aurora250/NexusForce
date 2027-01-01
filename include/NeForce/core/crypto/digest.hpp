#ifndef NEFORCE_CORE_CRYPTO_DIGEST_HPP__
#define NEFORCE_CORE_CRYPTO_DIGEST_HPP__

/**
 * @file digest.hpp
 * @brief 摘要算法标识
 *
 * 摘要算法枚举与元数据查询。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/string/string_view.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @enum digest_algorithm
 * @brief 摘要算法
 */
enum class digest_algorithm : uint8_t {
    sha256, ///< SHA-256，输出 32 字节
    sha384, ///< SHA-384，输出 48 字节
    sha512, ///< SHA-512，输出 64 字节
    sha1    ///< SHA-1，输出 20 字节
};

/**
 * @brief 获取摘要输出长度
 * @param algorithm 摘要算法
 * @return 摘要字节数；未知枚举值返回 0
 */
NEFORCE_NODISCARD NEFORCE_API size_t digest_size(digest_algorithm algorithm) noexcept;

/**
 * @brief 获取摘要算法名称
 * @param algorithm 摘要算法
 * @return 小写名称字符串；未知枚举值返回 "unknown"
 */
NEFORCE_NODISCARD NEFORCE_API string_view digest_name(digest_algorithm algorithm) noexcept;

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_DIGEST_HPP__
