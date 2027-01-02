#ifndef NEFORCE_CORE_CRYPTO_RSA_HPP__
#define NEFORCE_CORE_CRYPTO_RSA_HPP__

/**
 * @file rsa.hpp
 * @brief RSA 公钥、私钥与签名验证
 *
 * 提供 PKCS#1 v1.5 与 RSASSA-PSS 的签名、验签，密钥解析（PKCS#1 与 PKCS#8/SPKI）以及密钥生成。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/crypto/bigint.hpp"
#include "NeForce/core/crypto/digest.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

class NEFORCE_API rsa_public_key;
class NEFORCE_API rsa_private_key;
struct rsa_keygen_access;


/**
 * @class rsa_public_key
 * @brief RSA 公钥
 *
 * 持有模数与公开指数，提供 PKCS#1 v1.5 与 RSASSA-PSS 验签。
 */
class NEFORCE_API rsa_public_key {
public:
    /**
     * @brief 构造无效公钥
     */
    rsa_public_key() noexcept;

    /**
     * @brief 解析 DER 编码的 RSA 公钥
     * @param der 完整 DER 字节，支持 PKCS#1 RSAPublicKey 与 SubjectPublicKeyInfo
     * @return 解析成功且密钥合法时返回公钥，否则返回空
     */
    NEFORCE_NODISCARD static optional<rsa_public_key> parse(const_byte_view der);

    /**
     * @brief 判断公钥是否有效
     * @return 模数与公开指数合法且位数在 1024 到 8192 位之间时返回 true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 获取模数位数
     * @return 模数的二进制位数，无效公钥返回 0
     */
    NEFORCE_NODISCARD size_t bit_length() const noexcept;

    /**
     * @brief 获取模数字节长度
     * @return ceil(bit_length() / 8)，无效公钥返回 0
     */
    NEFORCE_NODISCARD size_t modulus_size() const noexcept;

    /**
     * @brief 验证 PKCS#1 v1.5 签名
     * @param algorithm 摘要算法
     * @param digest 摘要值，长度必须与 algorithm 的输出长度一致
     * @param signature 签名值，长度必须等于 modulus_size()
     * @return 签名有效返回 true，摘要长度不符、签名长度不符或内容不匹配返回 false
     */
    NEFORCE_NODISCARD bool verify_pkcs1(digest_algorithm algorithm, const_byte_view digest,
                                        const_byte_view signature) const;

    /**
     * @brief 验证 RSASSA-PSS 签名
     * @param algorithm 摘要算法，MGF1 使用同一摘要
     * @param digest 摘要值，长度必须与 algorithm 的输出长度一致
     * @param signature 签名值，长度必须等于 modulus_size()
     * @param salt_length 盐长度
     * @return 签名有效返回 true，参数非法、盐长度不匹配或编码不匹配返回 false
     */
    NEFORCE_NODISCARD bool verify_pss(digest_algorithm algorithm, const_byte_view digest, const_byte_view signature,
                                      size_t salt_length) const noexcept;

    /**
     * @brief 验证 MGF1 摘要与消息摘要不同的 RSASSA-PSS 签名
     * @param algorithm 消息摘要算法
     * @param mgf_algorithm MGF1 使用的摘要算法
     * @param digest 摘要值，长度必须与 algorithm 的输出长度一致
     * @param signature 签名值，长度必须等于 modulus_size()
     * @param salt_length 盐长度
     * @return 签名有效返回 true，参数非法、盐长度不匹配或编码不匹配返回 false
     * @note X.509 证书的 PSS 参数允许 MGF1 摘要与 hashAlgorithm 不同
     */
    NEFORCE_NODISCARD bool verify_pss(digest_algorithm algorithm, digest_algorithm mgf_algorithm,
                                      const_byte_view digest, const_byte_view signature,
                                      size_t salt_length) const noexcept;

private:
    rsa_public_key(bigint modulus, bigint exponent) noexcept;

    friend class rsa_private_key;

    bigint modulus_;
    bigint exponent_;
    size_t bit_length_;
    size_t modulus_size_;
};

/**
 * @class rsa_private_key
 * @brief RSA 私钥
 *
 * 持有完整私钥参数，提供 PKCS#1 v1.5 与 RSASSA-PSS 签名以及密钥生成。
 *
 * @warning 私钥对象包含敏感数据，不应写入日志或暴露给不可信代码
 */
class NEFORCE_API rsa_private_key {
public:
    /**
     * @brief 构造无效私钥
     */
    rsa_private_key() noexcept;

    /**
     * @brief 析构函数，清零全部私钥参数
     */
    ~rsa_private_key();

    rsa_private_key(const rsa_private_key& other);
    rsa_private_key& operator=(const rsa_private_key& other);

    rsa_private_key(rsa_private_key&& other) noexcept;
    rsa_private_key& operator=(rsa_private_key&& other) noexcept;

    /**
     * @brief 解析 DER 编码的 RSA 私钥
     * @param der 完整 DER 字节，支持 PKCS#1 RSAPrivateKey 与 PKCS#8 PrivateKeyInfo
     * @return 解析成功且密钥合法时返回私钥，否则返回空
     */
    NEFORCE_NODISCARD static optional<rsa_private_key> parse(const_byte_view der);

    /**
     * @brief 生成 RSA 私钥
     * @param bits 模数位数，仅支持 2048、3072 与 4096
     * @return 生成的私钥，公开指数固定为 65537
     * @throws value_exception bits 不是 2048、3072 或 4096 时抛出
     */
    NEFORCE_NODISCARD static rsa_private_key generate(size_t bits);

    /**
     * @brief 判断私钥是否有效
     * @return 私钥参数合法且位数在 1024 到 8192 位之间时返回 true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 获取模数位数
     * @return 模数的二进制位数，无效私钥返回 0
     */
    NEFORCE_NODISCARD size_t bit_length() const noexcept;

    /**
     * @brief 获取对应的公钥
     * @return 包含相同模数与公开指数的公钥
     * @throws value_exception 私钥无效时抛出
     */
    NEFORCE_NODISCARD rsa_public_key public_key() const;

    /**
     * @brief 生成 PKCS#1 v1.5 签名
     * @param algorithm 摘要算法
     * @param digest 摘要值，长度必须与 algorithm 的输出长度一致
     * @return 长度为 modulus_size() 的签名值
     * @throws value_exception 私钥无效、模数位数不在 2048 到 8192 位之间、摘要长度不符或模数过短时抛出
     */
    NEFORCE_NODISCARD byte_vector sign_pkcs1(digest_algorithm algorithm, const_byte_view digest) const;

    /**
     * @brief 生成 RSASSA-PSS 签名
     * @param algorithm 摘要算法，MGF1 使用同一摘要
     * @param digest 摘要值，长度必须与 algorithm 的输出长度一致
     * @param salt_length 盐长度
     * @return 长度为 modulus_size() 的签名值
     * @throws value_exception 私钥无效、模数位数不在 2048 到 8192 位之间、摘要长度不符或模数过短时抛出
     */
    NEFORCE_NODISCARD byte_vector sign_pss(digest_algorithm algorithm, const_byte_view digest,
                                           size_t salt_length) const;

private:
    friend struct rsa_keygen_access;

    rsa_private_key(bigint modulus, bigint exponent, bigint private_exponent, bigint prime1, bigint prime2,
                    bigint exponent1, bigint exponent2, bigint coefficient, bool has_crt) noexcept;

    NEFORCE_NODISCARD bigint private_exponentiate(const bigint& value) const;
    NEFORCE_NODISCARD byte_vector sign_encoded(const byte_vector& encoded) const;

    bigint modulus_;
    bigint exponent_;
    bigint private_exponent_;
    bigint prime1_;
    bigint prime2_;
    bigint exponent1_;
    bigint exponent2_;
    bigint coefficient_;
    bool has_crt_;
    bool valid_;
    size_t bit_length_;
    size_t modulus_size_;
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_RSA_HPP__
