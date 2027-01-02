#ifndef NEFORCE_CORE_ENCRYPT_AES128_HPP__
#define NEFORCE_CORE_ENCRYPT_AES128_HPP__

/**
 * @file aes128.hpp
 * @brief AES-128 分组加密算法
 *
 * 提供 128 位密钥的 AES 分组加解密。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/container/vector.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Encryption 加密算法
 * @{
 */

/**
 * @addtogroup AES128 AES-128
 * @brief AES-128 分组加密算法实现
 *
 * @section standards 遵循的国际标准
 * - **NIST FIPS PUB 197:2001**：高级加密标准 (AES)
 *   https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.197-upd1.pdf
 * - **NIST SP 800-38A:2001**：分组密码工作模式推荐 (ECB)
 *   https://csrc.nist.gov/pubs/sp/800/38/a/final
 *
 * @note 本实现不构成 FIPS 140-3、CAVP/ACVP 或 CMVP 验证/认证声明
 *
 * @section implementation_details 实现细节
 * | 特性     | 规范参数                 |
 * |----------|--------------------------|
 * | 密钥长度 | 128 位（16 字节）        |
 * | 分组长度 | 128 位（16 字节）        |
 * | 轮数     | 10 轮                    |
 * | 工作模式 | ECB（无填充，不使用 IV） |
 *
 * @warning ECB 模式不能隐藏明文分组的统计特征，除协议明确要求块级加解密外不应直接用于批量数据加密
 * @{
 */

/**
 * @struct AES128
 * @brief AES-128 分组加密算法结构体
 *
 * 提供静态方法进行 AES-128-ECB 加解密。
 */
struct NEFORCE_API AES128 {
    /**
     * @brief AES-128-ECB 加密
     * @param data 待加密数据，长度必须是 16 字节的倍数，可为空
     * @param key 16 字节密钥
     * @return 与输入等长的密文
     * @throws value_exception 密钥长度不是 16 字节或数据长度不是 16 字节的倍数时抛出
     */
    static byte_vector encrypt_ecb(const_byte_view data, const_byte_view key);

    /**
     * @brief AES-128-ECB 解密
     * @param data 待解密数据，长度必须是 16 字节的倍数，可为空
     * @param key 16 字节密钥
     * @return 与输入等长的明文
     * @throws value_exception 密钥长度不是 16 字节或数据长度不是 16 字节的倍数时抛出
     */
    static byte_vector decrypt_ecb(const_byte_view data, const_byte_view key);
};

/** @} */ // AES128

/** @} */ // Encryption

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ENCRYPT_AES128_HPP__
