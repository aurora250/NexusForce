#ifndef NEFORCE_CORE_ENCRYPT_AES_GCM_HPP__
#define NEFORCE_CORE_ENCRYPT_AES_GCM_HPP__

/**
 * @file aes_gcm.hpp
 * @brief AES-128/192/256-GCM 认证加密算法实现
 *
 * 支持 128/192/256 位密钥、任意长度 nonce 以及任意长度附加认证数据 AAD。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/container/vector.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup Encryption 加密算法
 * @{
 */

/**
 * @defgroup AESGCM AES-GCM
 * @brief AES-GCM 认证加密算法实现
 *
 * @section standards 遵循的国际标准
 * - **NIST FIPS PUB 197:2001**：高级加密标准 (AES)
 *   https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.197-upd1.pdf
 * - **NIST SP 800-38D:2007**：Galois/Counter Mode (GCM) 推荐
 *   https://csrc.nist.gov/pubs/sp/800/38/d/final
 *
 * @note 本实现不构成 FIPS 140-3、CAVP/ACVP 或 CMVP 验证/认证声明
 *
 * @section implementation_details 实现细节
 * | 特性            | 规范参数                                              |
 * |-----------------|-------------------------------------------------------|
 * | 密钥长度        | 128 / 192 / 256 位                                    |
 * | 分组长度        | 128 位                                                |
 * | GCM 标签长度    | 4 ~ 16 字节                                           |
 * | nonce 长度      | 任意长度；96 位使用 J0 = nonce || 0x00000001 快速路径 |
 * | J0 派生         | 非 96 位 nonce 按 SP 800-38D 算法 4 使用 GHASH 派生    |
 * | 明文长度        | 单条消息不超过 2^36-32 字节（2^32-2 个分组）           |
 * | 调用次数        | 同一密钥最多 2^32 次认证加密（SP 800-38D §8.3）        |
 *
 * @see https://csrc.nist.gov/pubs/sp/800/38/d/final
 * @{
 */

/**
 * @enum aes_key_size
 * @brief AES 密钥长度
 */
enum class aes_key_size : uint8_t {
    bits_128, ///< 128 位密钥，10 轮
    bits_192, ///< 192 位密钥，12 轮
    bits_256  ///< 256 位密钥，14 轮
};

/**
 * @class aes_gcm
 * @brief AES-GCM 认证加密算法类
 */
class NEFORCE_API aes_gcm {
public:
    /**
     * @brief 构造未初始化的 AES-GCM 对象
     */
    aes_gcm() noexcept;

    /**
     * @brief 构造并扩展指定长度的 AES 密钥
     * @param size 密钥长度枚举
     * @param key 密钥字节序列，长度必须与 size 匹配
     * @throws value_exception 当密钥长度与 size 不匹配或 size 非法时抛出
     */
    aes_gcm(aes_key_size size, const_byte_view key);

    aes_gcm(const aes_gcm&) = delete;
    aes_gcm& operator=(const aes_gcm&) = delete;

    aes_gcm(aes_gcm&& other) noexcept;
    aes_gcm& operator=(aes_gcm&& other) noexcept;

    /**
     * @brief 析构函数，清零内部扩展密钥
     */
    ~aes_gcm();

    /**
     * @brief 判断对象是否已完成密钥扩展
     * @return 已初始化返回 true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 获取密钥字节长度
     * @return 128/192/256 位密钥分别返回 16/24/32，未初始化时返回 0
     */
    NEFORCE_NODISCARD size_t key_size() const noexcept;

    /**
     * @brief 加密明文并生成认证标签
     * @param plaintext 明文，可为空
     * @param nonce 初始向量，不能为空，96 位时使用快速路径，其他长度按 GHASH 派生 J0
     * @param aad 附加认证数据，可为空
     * @param tag 输出认证标签缓冲区，不能为空，至少可写 tag_length 字节
     * @param tag_length 认证标签长度，取值范围 [4, 16]
     * @return 与明文等长的密文
     * @throws value_exception 当对象未初始化、nonce 为空、tag 为空指针、tag_length 越界、
     *                         明文超过 2^36-32 字节或同一密钥累计加密超过 2^32 次时抛出
     * @note 同一密钥下 nonce 不得重复使用
     */
    NEFORCE_NODISCARD byte_vector encrypt(const_byte_view plaintext, const_byte_view nonce, const_byte_view aad,
                                          byte_t* tag, size_t tag_length) const;

    /**
     * @brief 解密密文并验证认证标签
     * @param ciphertext 密文，可为空
     * @param nonce 初始向量，必须与加密时一致且不能为空
     * @param aad 附加认证数据，必须与加密时一致
     * @param tag 待验证的认证标签，长度必须在 [4, 16] 范围内
     * @return 与密文等长的明文
     * @throws value_exception 当对象未初始化、nonce 为空、标签长度越界、密文超过 2^36-32 字节
     *                         或认证失败时抛出；认证失败时已解密的明文会被清零
     */
    NEFORCE_NODISCARD byte_vector decrypt(const_byte_view ciphertext, const_byte_view nonce, const_byte_view aad,
                                          const_byte_view tag) const;

private:
    byte_t round_keys_[240];
    uint32_t rounds_;
    uint32_t key_bytes_;
    bool valid_;
    mutable uint64_t invocations_;
};

/** @} */ // AESGCM

/** @} */ // Encryption

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ENCRYPT_AES_GCM_HPP__
