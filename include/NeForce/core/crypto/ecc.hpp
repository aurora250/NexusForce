#ifndef NEFORCE_CORE_CRYPTO_ECC_HPP__
#define NEFORCE_CORE_CRYPTO_ECC_HPP__

/**
 * @file ecc.hpp
 * @brief NIST 素数曲线、ECDSA 与 ECDH
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/crypto/bigint.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @enum ec_curve
 * @brief 支持的 NIST 素数曲线
 */
enum class ec_curve : uint8_t {
    secp256r1, ///< P-256
    secp384r1, ///< P-384
    secp521r1  ///< P-521
};

/**
 * @struct ecdsa_signature
 * @brief ECDSA 签名分量
 */
struct ecdsa_signature {
    bigint r; ///< r 分量
    bigint s; ///< s 分量
};

/**
 * @class ec_public_key
 * @brief 椭圆曲线公钥
 */
class NEFORCE_API ec_public_key {
public:
    ec_public_key() noexcept;

    /**
     * @brief 从 SEC1 未压缩点解析公钥
     * @param curve 曲线
     * @param point 点编码（04 || X || Y）
     * @return 公钥；点非法时返回空
     */
    NEFORCE_NODISCARD static optional<ec_public_key> parse(ec_curve curve, const_byte_view point);

    NEFORCE_NODISCARD bool is_valid() const noexcept;
    NEFORCE_NODISCARD ec_curve curve() const noexcept;

    /**
     * @brief 导出未压缩点编码
     * @return 04 || X || Y
     */
    NEFORCE_NODISCARD byte_vector encode() const;

    /**
     * @brief 验证 ECDSA 签名
     * @param digest 摘要值
     * @param signature 签名分量
     * @return 验证通过返回 true
     */
    NEFORCE_NODISCARD bool verify(const_byte_view digest, const ecdsa_signature& signature) const;

private:
    friend class ec_private_key;
    ec_curve curve_{ec_curve::secp256r1};
    bigint x_;
    bigint y_;
    bool valid_{false};
};

/**
 * @class ec_private_key
 * @brief 椭圆曲线私钥
 */
class NEFORCE_API ec_private_key {
public:
    ec_private_key() noexcept;
    ~ec_private_key();

    ec_private_key(const ec_private_key& other);
    ec_private_key& operator=(const ec_private_key& other);

    ec_private_key(ec_private_key&& other) noexcept;
    ec_private_key& operator=(ec_private_key&& other) noexcept;

    /**
     * @brief 解析 SEC1 ECPrivateKey 或 PKCS#8 PrivateKeyInfo
     * @param der DER 数据
     * @return 私钥，输入非法时返回空
     */
    NEFORCE_NODISCARD static optional<ec_private_key> parse(const_byte_view der);

    /**
     * @brief 解析 SEC1 ECPrivateKey，并指定曲线
     * @param der DER 数据
     * @param curve 私钥省略 [0] 参数时使用的曲线
     * @return 私钥，输入非法时返回空
     */
    NEFORCE_NODISCARD static optional<ec_private_key> parse(const_byte_view der, ec_curve curve);

    /**
     * @brief 生成随机私钥
     * @param curve 曲线
     * @return 私钥
     */
    NEFORCE_NODISCARD static ec_private_key generate(ec_curve curve);

    /**
     * @brief 判断私钥是否有效
     * @return 标量位于 [1, n-1] 且对象由解析或生成得到时返回 true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 获取 NIST 素数曲线
     */
    NEFORCE_NODISCARD ec_curve curve() const noexcept;

    /**
     * @brief 计算对应公钥
     * @return 公钥
     * @throws value_exception 私钥无效或标量乘法得到无穷远点时抛出
     */
    NEFORCE_NODISCARD ec_public_key public_key() const;

    /**
     * @brief 计算 ECDSA 签名
     * @param digest 摘要值
     * @return 签名分量
     * @throws value_exception 私钥无效时抛出
     */
    NEFORCE_NODISCARD ecdsa_signature sign(const_byte_view digest) const;

    /**
     * @brief 计算 DER 编码的 ECDSA 签名
     * @param digest 摘要值
     * @return SEQUENCE { INTEGER r, INTEGER s }
     */
    NEFORCE_NODISCARD byte_vector sign_der(const_byte_view digest) const;

    /**
     * @brief ECDH 共享密钥
     * @param peer 对端公钥
     * @return x 坐标的定长大端字节
     * @throws value_exception 曲线不一致或共享密钥为无穷远点时抛出
     */
    NEFORCE_NODISCARD byte_vector exchange(const ec_public_key& peer) const;

private:
    ec_curve curve_{ec_curve::secp256r1};
    bigint scalar_;
    bool valid_{false};
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_ECC_HPP__
