#ifndef NEFORCE_CORE_HASH_SHA384_HPP__
#define NEFORCE_CORE_HASH_SHA384_HPP__

/**
 * @file sha384.hpp
 * @brief SHA-384 哈希算法实现
 *
 * SHA-384 属于 SHA-2 家族，采用 1024 位分组与 80 轮压缩函数，
 * 输出截断为 384 位，用于 TLS 1.2/1.3 与证书签名。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/string/string.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup HashCrypto
 * @{
 */

/**
 * @struct SHA384
 * @brief SHA-384 哈希算法结构体
 */
struct NEFORCE_API SHA384 {
    /**
     * @brief 计算 SHA-384 哈希值
     * @param data 输入数据
     * @return 48 字节的哈希值
     */
    static byte_vector hash(const_byte_view data);

    /**
     * @brief 计算 SHA-384 哈希值的十六进制表示
     * @param data 输入数据
     * @return 96 字符的小写十六进制字符串
     */
    static string hash_hex(const_byte_view data);
};

/**
 * @brief SHA-384 哈希便捷函数
 * @param data 输入数据
 * @return 48 字节的哈希值
 */
NEFORCE_ALWAYS_INLINE_INLINE byte_vector sha384(const const_byte_view data) { return SHA384::hash(data); }

/**
 * @brief SHA-384 哈希便捷函数
 * @param data 输入数据
 * @return 48 字节的哈希值
 */
NEFORCE_ALWAYS_INLINE_INLINE byte_vector sha384(const byte_vector& data) { return SHA384::hash(data.view()); }

/** @} */ // HashCrypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_HASH_SHA384_HPP__
