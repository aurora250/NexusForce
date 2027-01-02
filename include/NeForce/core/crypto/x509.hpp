#ifndef NEFORCE_CORE_CRYPTO_X509_HPP__
#define NEFORCE_CORE_CRYPTO_X509_HPP__

/**
 * @file x509.hpp
 * @brief X.509 证书解析与签名验证
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/container/vector.hpp"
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
 * @enum x509_purpose
 * @brief 证书用途
 */
enum class x509_purpose : uint8_t {
    any,         ///< 不限定用途
    server_auth, ///< TLS 服务器认证（id-kp-serverAuth）
    client_auth  ///< TLS 客户端认证（id-kp-clientAuth）
};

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
     *
     * 名称字段中的 UTF8String、BMPString、UniversalString、PrintableString、IA5String、T61String 等
     * 会按 ASN.1 编码规则解码为 UTF-8，非法字符串编码使证书解析失败。
     */
    NEFORCE_NODISCARD string to_string() const;

    /**
     * @brief 获取 Common Name
     * @return CN 经过 RFC 2253 转义的 UTF-8 文本，不存在时返回空字符串
     */
    NEFORCE_NODISCARD string common_name() const;

    /**
     * @brief 按 RFC 5280 §7.1 比较两个名称
     * @param other 另一个名称
     * @return 名称等价时返回 true
     *
     * RDN 顺序必须一致，同一 RDN 内属性顺序无关。
     * DirectoryString 等字符串值按大小写不敏感和 ASCII 空白规范化比较，同时保留原始 DER 编码与序列化结果。
     */
    NEFORCE_NODISCARD bool equals(const x509_name& other) const noexcept;

    NEFORCE_NODISCARD bool is_empty() const noexcept;

private:
    friend class x509_cert;
    friend struct x509_cert_access;
    friend struct x509_name_access;

    byte_vector raw_;
    string text_;
    string common_name_;
    vector<vector<string>> canonical_rdns_;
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
     *
     * 为兼容现实 trust anchor，解析阶段接受 serial=0。
     * 证书路径验证仅允许显式 trust anchor 使用 serial=0，非 trust anchor 证书会被拒绝。
     */
    NEFORCE_NODISCARD static optional<x509_cert> parse(const_byte_view der);

    /**
     * @brief 解析 PEM 编码的证书
     * @param pem PEM 文本
     * @return 证书，解码失败或分块标签不是 CERTIFICATE 时返回空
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
     *
     * serial=0 仅可作为现实 trust anchor 的兼容输入，
     * 解析成功后仍需经 `x509_store` 的 trust-anchor 校验约束。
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
     * @brief 获取证书签名算法
     * @return 证书外层签名算法，证书无效或签名算法不受支持时返回空
     */
    NEFORCE_NODISCARD optional<signature_algorithm> certificate_signature_algorithm() const;

    /**
     * @brief 是否包含 subjectAltName 扩展
     * @note 主机名校验只使用 SAN 中的 dNSName，不存在 commonName 回退
     */
    NEFORCE_NODISCARD bool has_subject_alt_name() const;

    /**
     * @brief 是否包含 keyUsage 扩展
     */
    NEFORCE_NODISCARD bool has_key_usage() const;

    /**
     * @brief keyUsage 是否允许证书签名（keyCertSign）
     */
    NEFORCE_NODISCARD bool key_cert_sign() const;

    /**
     * @brief basicConstraints 是否包含 pathLenConstraint
     */
    NEFORCE_NODISCARD bool has_path_len_constraint() const;

    /**
     * @brief 获取 pathLenConstraint
     * @return 未设置时返回 0
     */
    NEFORCE_NODISCARD uint32_t path_len_constraint() const;

    /**
     * @brief 是否包含无法识别的 critical 扩展
     * @note 校验证书链时应拒绝此类证书
     */
    NEFORCE_NODISCARD bool has_unknown_critical_extension() const;

    /**
     * @brief 获取 subjectAltName 中的 DNS 名称
     */
    NEFORCE_NODISCARD vector<string> dns_names() const;

    /**
     * @brief 获取 subjectAltName 中的 IP 地址
     * @return 规范化文本形式
     */
    NEFORCE_NODISCARD vector<string> ip_addresses() const;

    /**
     * @brief 获取 subjectAltName 中的 rfc822Name 邮箱地址
     */
    NEFORCE_NODISCARD vector<string> email_addresses() const;

    /**
     * @brief 获取 subjectAltName 中的 URI
     */
    NEFORCE_NODISCARD vector<string> uri_names() const;

    /**
     * @brief 是否包含 extendedKeyUsage 扩展
     */
    NEFORCE_NODISCARD bool has_extended_key_usage() const;

    /**
     * @brief 判断 extendedKeyUsage 是否允许指定用途
     * @param purpose 用途
     * @return 未携带 EKU、包含 anyExtendedKeyUsage 或包含对应用途时返回 true
     * @note 未携带 EKU 表示不限制用途，anyExtendedKeyUsage 等价于不限制用途
     */
    NEFORCE_NODISCARD bool permits_purpose(x509_purpose purpose) const;

    /**
     * @brief 是否包含 nameConstraints 扩展
     */
    NEFORCE_NODISCARD bool has_name_constraints() const;

    /**
     * @brief 判断本证书的 nameConstraints 是否允许 subordinate 的全部名称
     * @param subordinate 链中位于本证书之下的证书
     * @return subordinate 的 SAN 与 CN 回退名称均满足约束时返回 true
     *
     * 支持 DNS、IP、rfc822Name 与 URI 约束。
     * 空的 permittedSubtrees 类型不限制该类型名称，excludedSubtrees 始终生效。
     */
    NEFORCE_NODISCARD bool permits_certificate(const x509_cert& subordinate) const;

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
    friend struct x509_cert_access;

    struct impl;
    shared_ptr<const impl> impl_;

    static bool parse_extension(const asn1_element& extension, impl* data);
    static bool parse_extensions(const asn1_element& wrapper, impl* data);
    static unique_ptr<x509_cert::impl> parse_certificate(const_byte_view der);
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_X509_HPP__
