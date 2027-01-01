#ifndef NEFORCE_CORE_CRYPTO_KEY_HPP__
#define NEFORCE_CORE_CRYPTO_KEY_HPP__

/**
 * @file key.hpp
 * @brief 公私钥统一载体
 *
 * 将 RSA、ECDSA 与 Ed25519 的公私钥封装为统一类型，
 * 并提供 SubjectPublicKeyInfo 解析、签名算法分派与签名验证。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/crypto/curve25519.hpp"
#include "NeForce/core/crypto/ecc.hpp"
#include "NeForce/core/crypto/rsa.hpp"
#include "NeForce/core/crypto/signature.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @class public_key
 * @brief 公钥
 */
class NEFORCE_API public_key {
public:
    /**
     * @enum algorithm
     * @brief 公钥算法
     */
    enum class algorithm : uint8_t {
        rsa,    ///< RSA
        ec,     ///< NIST
        ed25519 ///< Ed25519
    };

    public_key() noexcept;

    /**
     * @brief 解析 SubjectPublicKeyInfo
     * @param spki DER 数据
     * @return 公钥，算法不支持或数据非法时返回空
     */
    NEFORCE_NODISCARD static optional<public_key> parse(const_byte_view spki);

    NEFORCE_NODISCARD static optional<public_key> from_rsa(const rsa_public_key& key);
    NEFORCE_NODISCARD static optional<public_key> from_ec(const ec_public_key& key);
    NEFORCE_NODISCARD static optional<public_key> from_ed25519(const ed25519_public_key& key);

    NEFORCE_NODISCARD bool is_valid() const noexcept;
    NEFORCE_NODISCARD algorithm type() const noexcept;
    NEFORCE_NODISCARD optional<rsa_public_key> as_rsa() const;
    NEFORCE_NODISCARD optional<ec_public_key> as_ec() const;
    NEFORCE_NODISCARD optional<ed25519_public_key> as_ed25519() const;

    /**
     * @brief 验证签名
     * @param algorithm 签名算法
     * @param message 原始消息
     * @param signature 签名
     * @return 验证通过返回 true
     */
    NEFORCE_NODISCARD bool verify(signature_algorithm algorithm, const_byte_view message,
                                  const_byte_view signature) const;

private:
    algorithm type_{algorithm::rsa};
    optional<rsa_public_key> rsa_;
    optional<ec_public_key> ec_;
    optional<ed25519_public_key> ed_;
};

/**
 * @class private_key
 * @brief 私钥
 */
class NEFORCE_API private_key {
public:
    private_key() noexcept;
    ~private_key();
    private_key(private_key&& other) noexcept;
    private_key& operator=(private_key&& other) noexcept;

    private_key(const private_key&) = delete;
    private_key& operator=(const private_key&) = delete;

    /**
     * @brief 解析 PKCS#8、PKCS#1 或 SEC1 私钥
     * @param der DER 数据
     * @return 私钥，算法不支持或数据非法时返回空
     */
    NEFORCE_NODISCARD static optional<private_key> parse(const_byte_view der);

    /**
     * @brief 解析 PEM 私钥
     * @param pem PEM 文本
     * @return 私钥，解码失败时返回空
     */
    NEFORCE_NODISCARD static optional<private_key> parse_pem(string_view pem);

    NEFORCE_NODISCARD bool is_valid() const noexcept;
    NEFORCE_NODISCARD public_key::algorithm type() const noexcept;

    /**
     * @brief 计算对应公钥
     * @return 公钥，私钥无效时返回无效公钥
     */
    NEFORCE_NODISCARD public_key corresponding_public_key() const;

    /**
     * @brief 对消息签名
     * @param algorithm 签名算法
     * @param message 原始消息
     * @return 签名，算法与密钥不匹配时抛 value_exception
     */
    NEFORCE_NODISCARD byte_vector sign(signature_algorithm algorithm, const_byte_view message) const;

private:
    public_key::algorithm type_{public_key::algorithm::rsa};
    optional<rsa_private_key> rsa_;
    optional<ec_private_key> ec_;
    optional<ed25519_private_key> ed_;
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_KEY_HPP__
