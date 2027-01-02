#ifndef NEFORCE_CORE_CRYPTO_CURVE25519_HPP__
#define NEFORCE_CORE_CRYPTO_CURVE25519_HPP__

/**
 * @file curve25519.hpp
 * @brief X25519 密钥交换与 Ed25519 签名
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/memory/memory_view.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

class public_key;


/**
 * @brief X25519 私钥
 */
using x25519_private_key = array<byte_t, 32>;

/**
 * @brief X25519 公钥
 */
using x25519_public_key = array<byte_t, 32>;

/**
 * @brief Ed25519 私钥
 */
using ed25519_private_key = array<byte_t, 32>;

/**
 * @brief Ed25519 公钥
 */
using ed25519_public_key = array<byte_t, 32>;


/**
 * @class x25519
 * @brief X25519 密钥交换
 */
class NEFORCE_API x25519 {
public:
    /**
     * @brief 生成随机私钥
     * @return 32 字节随机私钥
     */
    NEFORCE_NODISCARD static x25519_private_key generate_private();

    /**
     * @brief 从私钥计算公钥
     * @param private_key 私钥
     * @return 32 字节公钥
     */
    NEFORCE_NODISCARD static x25519_public_key public_from_private(const x25519_private_key& private_key);

    /**
     * @brief 计算共享密钥
     * @param private_key 本方私钥
     * @param peer_public 对端公钥
     * @return 32 字节共享密钥
     * @throws value_exception 对端公钥产生全零共享密钥时抛出
     */
    NEFORCE_NODISCARD static x25519_public_key exchange(const x25519_private_key& private_key,
                                                        const x25519_public_key& peer_public);
};

/**
 * @class ed25519
 * @brief Ed25519 签名
 */
class NEFORCE_API ed25519 {
public:
    /**
     * @brief 生成随机私钥种子
     * @return 32 字节私钥种子
     */
    NEFORCE_NODISCARD static ed25519_private_key generate_private();

    /**
     * @brief 判断私钥种子是否可用
     * @param private_key 32 字节种子
     * @return 种子不全为零时返回 true
     */
    NEFORCE_NODISCARD static bool is_valid_private_key(const ed25519_private_key& private_key) noexcept;

    /**
     * @brief 判断公钥是否合法
     * @param public_key 32 字节压缩公钥
     * @return 规范编码、非 identity 且属于素数阶子群时返回 true
     *
     * Ed25519 群阶为 8L。只拒绝小阶点不足以接受所有合法公钥，校验要求 [L]A 为单位元。
     */
    NEFORCE_NODISCARD static bool is_valid_public_key(const ed25519_public_key& public_key);

    /**
     * @brief 从私钥种子计算公钥
     * @param private_key 32 字节种子
     * @return 32 字节压缩公钥
     * @throws value_exception 种子未初始化时抛出
     */
    NEFORCE_NODISCARD static ed25519_public_key public_from_private(const ed25519_private_key& private_key);

    /**
     * @brief 对消息签名
     * @param private_key 32 字节种子
     * @param message 消息
     * @return 64 字节签名
     * @throws value_exception 种子未初始化时抛出
     */
    NEFORCE_NODISCARD static array<byte_t, 64> sign(const ed25519_private_key& private_key, const_byte_view message);

    /**
     * @brief 验证签名
     * @param public_key 32 字节压缩公钥
     * @param message 消息
     * @param signature 64 字节签名
     * @return 验证通过返回 true
     */
    NEFORCE_NODISCARD static bool verify(const ed25519_public_key& public_key, const_byte_view message,
                                         const_byte_view signature);

private:
    friend class public_key;

    NEFORCE_NODISCARD static bool verify_validated(const ed25519_public_key& public_key, const_byte_view message,
                                                   const_byte_view signature);
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_CURVE25519_HPP__
