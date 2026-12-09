#ifndef NEFORCE_CORE_CRYPTO_X509_HPP__
#define NEFORCE_CORE_CRYPTO_X509_HPP__

/**
 * @file x509.hpp
 * @brief X.509 证书解析与签名验证
 */

#include "NeForce/core/crypto/asn1.hpp"
#include "NeForce/core/crypto/key.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/string/string.hpp"
#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @class x509_name
 * @brief 证书名称
 */
class NEFORCE_API x509_name {
public:
    x509_name() noexcept;

    /**
     * @brief 转换为 RFC 2253 字符串
     * @return 形如 "CN=example.com,O=Example,C=US" 的文本
     */
    NEFORCE_NODISCARD string to_string() const;

    /**
     * @brief 获取 Common Name
     * @return CN 值；不存在时返回空字符串
     */
    NEFORCE_NODISCARD string common_name() const;

    /**
     * @brief 比较两个名称的 DER 编码
     * @param other 另一个名称
     * @return 完全相同返回 true
     */
    NEFORCE_NODISCARD bool equals(const x509_name& other) const noexcept;

    NEFORCE_NODISCARD bool is_empty() const noexcept;

private:
    friend class x509_cert;
    friend struct x509_name_access;

    byte_vector raw_;
    string text_;
    string common_name_;
};

/**
 * @class x509_cert
 * @brief 不可变 X.509 证书
 */
class NEFORCE_API x509_cert {
public:
    x509_cert() noexcept;

    /**
     * @brief 解析 DER 编码的证书
     * @param der DER 数据
     * @return 证书，结构非法时返回空
     */
    NEFORCE_NODISCARD static optional<x509_cert> parse(const_byte_view der);

    /**
     * @brief 解析 PEM 编码的证书
     * @param pem PEM 文本
     * @return 证书，解码失败时返回空
     */
    NEFORCE_NODISCARD static optional<x509_cert> parse_pem(string_view pem);

    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 导出 DER 编码
     */
    NEFORCE_NODISCARD byte_vector der() const;

    /**
     * @brief 导出 PEM 编码
    */
    NEFORCE_NODISCARD string pem() const;

    /**
     * @brief 获取原始 DER 视图
     */
    NEFORCE_NODISCARD const_byte_view raw() const noexcept;

    /**
     * @brief 获取证书版本
     */
    NEFORCE_NODISCARD uint32_t version() const;

    /**
     * @brief 获取序列号的十六进制字符串
     */
    NEFORCE_NODISCARD string serial_number() const;

    NEFORCE_NODISCARD x509_name subject() const;
    NEFORCE_NODISCARD x509_name issuer() const;

    NEFORCE_NODISCARD system_clock::time_point not_before() const;
    NEFORCE_NODISCARD system_clock::time_point not_after() const;

    /**
     * @brief 获取 SubjectPublicKeyInfo 解析出的公钥
     */
    NEFORCE_NODISCARD public_key subject_public_key() const;

    /**
     * @brief 获取 SubjectPublicKeyInfo 的 DER 编码
     * @return 公钥信息的完整 DER 编码
     */
    NEFORCE_NODISCARD byte_vector subject_public_key_info() const;

    /**
     * @brief 获取 subjectAltName 中的 DNS 名称
     */
    NEFORCE_NODISCARD vector<string> dns_names() const;

    /**
     * @brief 获取 subjectAltName 中的 IP 地址
     */
    NEFORCE_NODISCARD vector<string> ip_addresses() const;

    /**
     * @brief 是否为 CA
     */
    NEFORCE_NODISCARD bool is_ca() const;

    /**
     * @brief 是否自签名
     */
    NEFORCE_NODISCARD bool is_self_signed() const;

    /**
     * @brief 用签发者公钥验证本证书签名
     * @param issuer 签发者证书
     * @return 验证通过返回 true
     */
    NEFORCE_NODISCARD bool verify_signature(const x509_cert& issuer) const;

private:
    struct impl;
    shared_ptr<const impl> impl_;

    static bool parse_extension(const asn1_element& extension, impl* data);
    static void parse_extensions(const asn1_element& wrapper, impl* data);
    static unique_ptr<x509_cert::impl> parse_certificate(const_byte_view der);
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_X509_HPP__
