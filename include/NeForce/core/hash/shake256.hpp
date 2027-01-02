#ifndef NEFORCE_CORE_HASH_SHAKE256_HPP__
#define NEFORCE_CORE_HASH_SHAKE256_HPP__

/**
 * @file shake256.hpp
 * @brief SHAKE256 可扩展输出函数实现
 *
 * 此文件提供了 FIPS 202 定义的 SHAKE256 可扩展输出函数。
 * SHAKE256 基于 Keccak-f[1600] 海绵结构，安全强度与 SHA3-256 相同，
 * 但输出长度可在计算时任意指定，适用于 Ed448 签名、后量子算法与掩码派生等场景。
 */

#include "NeForce/core/string/string.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup HashCrypto
 * @{
 */

/**
 * @defgroup SHAKE256 SHAKE256
 * @ingroup HashCrypto
 * @brief SHAKE256 可扩展输出函数
 *
 * @section standards 遵循的国际标准
 * - **NIST FIPS PUB 202:2015**：SHA-3 标准：基于置换的哈希与可扩展输出函数
 *   https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.202.pdf
 *
 * @note 本实现不构成 FIPS 140-3、CAVP/ACVP 或 CMVP 验证/认证声明
 *
 * @section implementation_details 实现细节
 * | 特性     | 规范参数                                  |
 * |----------|-------------------------------------------|
 * | 置换     | Keccak-f[1600]，24 轮                     |
 * | 速率     | 1088 位（136 字节）                       |
 * | 容量     | 512 位                                    |
 * | 填充     | 0x1F ... 0x80（域分隔符 0x1F）             |
 * | 输出     | 任意长度（可扩展输出，XOF）                |
 * | 字节序   | 小端（FIPS 202 §B.1）                     |
 *
 * @section usage 适用场景
 * - Ed448 签名（RFC 8032）
 * - 后量子密码算法（如 Dilithium、Kyber 的哈希原语）
 * - 需要任意长度伪随机输出的掩码派生与密钥扩展
 *
 * @warning 哈希函数不能抵御针对低熵输入的离线暴力破解，口令存储请使用专用慢哈希
 *
 * @see https://csrc.nist.gov/projects/hash-functions
 * @see https://www.rfc-editor.org/rfc/rfc8032.html
 * @{
 */

/**
 * @struct SHAKE256
 * @brief SHAKE256 可扩展输出函数
 */
struct NEFORCE_API SHAKE256 {
    /**
     * @brief 按指定长度计算 SHAKE256 输出
     * @param data 输入数据
     * @param output_length 输出字节数，可为 0
     * @return 长度为 output_length 的输出字节序列
     */
    static byte_vector hash(const_byte_view data, size_t output_length);

    /**
     * @brief 按指定长度计算 SHAKE256 输出的十六进制表示
     * @param data 输入数据
     * @param output_length 输出字节数，可为 0
     * @return 长度为 2 * output_length 的小写十六进制字符串
     */
    static string hash_hex(const_byte_view data, size_t output_length);
};

/**
 * @brief SHAKE256 便捷函数
 * @param data 输入数据
 * @param output_length 输出字节数
 * @return 指定长度的输出
 */
NEFORCE_ALWAYS_INLINE_INLINE byte_vector shake256(const const_byte_view data, const size_t output_length) {
    return SHAKE256::hash(data, output_length);
}

/**
 * @brief SHAKE256 便捷函数
 * @param data 输入数据
 * @param output_length 输出字节数
 * @return 指定长度的输出
 */
NEFORCE_ALWAYS_INLINE_INLINE byte_vector shake256(const byte_vector& data, const size_t output_length) {
    return SHAKE256::hash(data.view(), output_length);
}

/**
 * @brief SHAKE256 十六进制便捷函数
 * @param data 输入数据
 * @param output_length 输出字节数
 * @return 小写十六进制字符串
 */
NEFORCE_ALWAYS_INLINE_INLINE string shake256_hex(const const_byte_view data, const size_t output_length) {
    return SHAKE256::hash_hex(data, output_length);
}

/**
 * @brief SHAKE256 十六进制便捷函数
 * @param data 输入字符串
 * @param output_length 输出字节数
 * @return 小写十六进制字符串
 */
NEFORCE_ALWAYS_INLINE_INLINE string shake256_hex(const string_view data, const size_t output_length) {
    return SHAKE256::hash_hex({reinterpret_cast<const byte_t*>(data.data()), data.size()}, output_length);
}

/**
 * @brief SHAKE256 十六进制便捷函数
 * @param data 输入字符串
 * @param output_length 输出字节数
 * @return 小写十六进制字符串
 */
NEFORCE_ALWAYS_INLINE_INLINE string shake256_hex(const string& data, const size_t output_length) {
    return SHAKE256::hash_hex({reinterpret_cast<const byte_t*>(data.data()), data.size()}, output_length);
}

/** @} */ // SHAKE256

/** @} */ // HashCrypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_HASH_SHAKE256_HPP__
