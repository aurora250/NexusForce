#ifndef NEFORCE_CORE_CRYPTO_CRL_HPP__
#define NEFORCE_CORE_CRYPTO_CRL_HPP__

/**
 * @file crl.hpp
 * @brief X.509 证书吊销列表解析、吊销查询与签名验证
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/crypto/asn1.hpp"
#include "NeForce/core/crypto/x509.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/string/string.hpp"
#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @struct crl_extension
 * @brief CRL 或吊销条目上的扩展
 */
struct crl_extension {
    string oid;        ///< 点分十进制扩展标识符
    byte_vector value; ///< 扩展值的原始 OCTET STRING 内容
    bool critical;     ///< 是否为 critical 扩展
};

/**
 * @struct crl_scope
 * @brief CRL 的 issuingDistributionPoint 作用域
 */
struct crl_scope {
    bool only_contains_user_certs{false};      ///< 仅包含用户证书的吊销信息
    bool only_contains_ca_certs{false};        ///< 仅包含 CA 证书的吊销信息
    bool only_contains_attribute_certs{false}; ///< 仅包含属性证书的吊销信息
    bool indirect_crl{false};                  ///< 是否为间接 CRL
    bool only_some_reasons{false};             ///< 是否仅包含部分吊销原因
    uint32_t reasons{0};                       ///< ReasonFlags 位图：第 i 位对应 ReasonFlags 的第 i 位
    byte_vector distribution_point;            ///< distributionPoint 内层 DER，未携带时为空
};

/**
 * @struct crl_revoked_certificate
 * @brief CRL 中的单个吊销条目
 */
struct crl_revoked_certificate {
    string serial_number;                     ///< 规范化序列号，大写十六进制、去掉多余前导零，负整数条目以 '-' 开头
    system_clock::time_point revocation_date; ///< 吊销时间
    vector<crl_extension> extensions;         ///< 吊销条目扩展
    bool has_certificate_issuer{false};       ///< 条目是否显式携带 certificateIssuer 扩展
    string certificate_issuer;                ///< 生效的证书颁发者名称，显式扩展、继承的前序条目或 CRL 颁发者
    byte_vector certificate_issuer_der;       ///< 生效颁发者名称的 DER 编码
    bool has_reason{false};                   ///< 是否携带 reasonCode 扩展
    uint32_t reason{0};                       ///< CRLReason 枚举值，未携带时为 0
};


/**
 * @class crl
 * @brief 不可变 X.509 证书吊销列表
 *
 * 支持 DER 与 PEM 编码的 CertificateList，提供颁发者、更新时间、吊销条目与 CRL 扩展访问，并提供签名验证。
 * 签名验证支持 PKCS#1 v1.5、RSASSA-PSS、ECDSA 与 Ed25519。
 */
class NEFORCE_API crl {
public:
    /**
     * @brief 构造无效 CRL
     */
    crl() noexcept;

    /**
     * @brief 解析 DER 编码的 CertificateList
     * @param der DER 数据
     * @return CRL，结构非法或违反严格 DER/语义约束时返回空
     */
    NEFORCE_NODISCARD static optional<crl> parse(const_byte_view der);

    /**
     * @brief 解析 PEM 编码的 CRL
     * @param pem PEM 文本
     * @return CRL，分块标签不是 X509 CRL 或内容非法时返回空
     */
    NEFORCE_NODISCARD static optional<crl> parse_pem(string_view pem);

    /**
     * @brief 判断是否持有有效 CRL
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 导出 DER 编码
     */
    NEFORCE_NODISCARD byte_vector der() const;

    /**
     * @brief 获取原始 DER 视图
     */
    NEFORCE_NODISCARD const_byte_view raw() const noexcept;

    /**
     * @brief 获取 CRL 版本
     * @return 1 或 2；未携带 version 字段的 CRL 返回 1
     */
    NEFORCE_NODISCARD uint32_t version() const;

    /**
     * @brief 获取颁发者名称的 RFC 2253 文本
     * @return 形如 "CN=Example CA,O=Example" 的文本
     */
    NEFORCE_NODISCARD string issuer_name() const;

    /**
     * @brief 获取颁发者名称的 DER 编码
     * @return Name 的完整 DER 编码
     */
    NEFORCE_NODISCARD const_byte_view issuer_der() const noexcept;

    /**
     * @brief 获取 thisUpdate 时间
     */
    NEFORCE_NODISCARD system_clock::time_point this_update() const;

    /**
     * @brief 获取 nextUpdate 时间
     * @return 未携带 nextUpdate 时返回零值时间点
     */
    NEFORCE_NODISCARD system_clock::time_point next_update() const;

    /**
     * @brief 是否携带 nextUpdate
     */
    NEFORCE_NODISCARD bool has_next_update() const noexcept;

    /**
     * @brief 获取全部吊销条目
     */
    NEFORCE_NODISCARD vector<crl_revoked_certificate> revoked_certificates() const;

    /**
     * @brief 获取吊销条目数量
     */
    NEFORCE_NODISCARD size_t revoked_count() const noexcept;

    /**
     * @brief 获取 CRL 级扩展
     */
    NEFORCE_NODISCARD vector<crl_extension> extensions() const;

    /**
     * @brief 查询规范化序列号是否被吊销
     * @param serial_number 序列号，大小写不敏感，允许带前导零
     * @return 被吊销返回 true
     */
    NEFORCE_NODISCARD bool is_revoked(string_view serial_number) const;

    /**
     * @brief 查询证书是否被吊销
     * @param certificate 待查询证书
     * @return 证书序列号出现在本 CRL 中返回 true
     */
    NEFORCE_NODISCARD bool is_revoked(const x509_cert& certificate) const;

    /**
     * @brief 判断本 CRL 是否由指定证书对应的 CA 颁发
     * @param issuer 颁发该 CRL 的 CA 证书
     * @return CRL 颁发者名称与 issuer 的 subject 名称相同时返回 true
     */
    NEFORCE_NODISCARD bool issued_by(const x509_cert& issuer) const;

    /**
     * @brief 判断本 CRL 是否包含无法识别或不支持的 critical 扩展
     * @return 存在影响适用范围的未处理扩展时返回 true
     * @note 无法识别或不支持的 critical 扩展会使 CRL 的吊销语义不可靠，调用方应拒绝使用该 CRL
     */
    NEFORCE_NODISCARD bool has_unknown_critical_extension() const noexcept;

    /**
     * @brief 判断 CRL 在指定时刻是否处于有效期内
     * @param now 参考时刻
     * @return now 不早于 thisUpdate 且不晚于 nextUpdate 时返回 true
     * @note 未携带 nextUpdate 时只检查 thisUpdate，调用方如需强制要求 nextUpdate 应自行检查
     */
    NEFORCE_NODISCARD bool is_time_valid(system_clock::time_point now) const noexcept;

    /**
     * @brief 用颁发者公钥验证 CRL 签名
     * @param issuer 颁发该 CRL 的 CA 证书
     * @return 签名验证通过返回 true
     * @note 仅验证签名本身，不检查签名者与颁发者名称是否匹配、不检查有效期，也不检查扩展
     */
    NEFORCE_NODISCARD bool verify_signature(const x509_cert& issuer) const;

    /**
     * @brief 判断是否为 delta CRL
     * @return 携带 DeltaCRLIndicator 扩展时返回 true
     */
    NEFORCE_NODISCARD bool is_delta() const noexcept;

    /**
     * @brief 获取 CRL 编号
     * @return 编号，未携带时返回空
     */
    NEFORCE_NODISCARD optional<uint64_t> crl_number() const;

    /**
     * @brief 获取 delta CRL 的基准编号（DeltaCRLIndicator 的 BaseCRLNumber）
     * @return 基准 CRL 编号，非 delta CRL 或未携带时返回空
     */
    NEFORCE_NODISCARD optional<uint64_t> base_crl_number() const;

    /**
     * @brief 是否携带 issuingDistributionPoint 扩展
     */
    NEFORCE_NODISCARD bool has_issuing_distribution_point() const noexcept;

    /**
     * @brief 获取 issuingDistributionPoint 描述的作用域
     * @return 作用域，未携带该扩展时返回空
     */
    NEFORCE_NODISCARD optional<crl_scope> scope() const;

    /**
     * @brief 是否携带 FreshestCRL 扩展
     */
    NEFORCE_NODISCARD bool has_freshest_crl() const noexcept;

    /**
     * @brief 获取 FreshestCRL 中的 DistributionPoint 数量
     */
    NEFORCE_NODISCARD size_t freshest_crl_count() const noexcept;

    /**
     * @brief 判断 CRL 是否覆盖指定证书
     * @param certificate 被检查证书
     * @return IDP 的证书类型约束与 distributionPoint 名称均允许该证书时返回 true
     *
     * 证书携带 CRL Distribution Points 且 CRL 携带 IDP distributionPoint 时，必须存在匹配的 fullName。
     * 缺失名称、重复名称、相对名称或不支持的 GeneralName 均按 fail-closed 返回 false。
     *
     * @note onlySomeReasons 覆盖仍需由调用方另行处理
     */
    NEFORCE_NODISCARD bool applies_to(const x509_cert& certificate) const;

    /**
     * @brief 判断 CRL 是否覆盖全部吊销原因
     * @return 未携带 IDP 或未设置 onlySomeReasons 时返回 true
     */
    NEFORCE_NODISCARD bool covers_all_revocation_reasons() const noexcept;

    /**
     * @brief 判断本 delta CRL 是否可应用于指定完整 CRL
     * @param base 完整 CRL
     * @return 颁发者、作用域、BaseCRLNumber 与 CRL 编号单调性均满足时返回 true
     *
     * 要求 base 携带 cRLNumber、本 CRL 携带 DeltaCRLIndicator 且本 CRL 编号大于基准编号。
     */
    NEFORCE_NODISCARD bool is_delta_compatible(const crl& base) const;

    /**
     * @brief 将本 CRL 与指定 delta CRL 合并后查询证书是否被吊销
     * @param certificate 被检查证书
     * @param delta 待应用的 delta CRL
     * @return true 表示吊销，false 表示未吊销，两者不兼容或无法给出确定结论时返回空
     *
     * delta 中 removeFromCRL 条目会抵消 base 中的吊销记录，
     * 仅在 base 与 delta 均覆盖全部吊销原因时才会返回 false。
     */
    NEFORCE_NODISCARD optional<bool> is_revoked_with_delta(const x509_cert& certificate, const crl& delta) const;

private:
    struct impl;
    shared_ptr<const impl> impl_;

    static unique_ptr<impl> parse_certificate_list(const_byte_view der);
    static bool interpret_crl_extensions(impl& data);

    NEFORCE_NODISCARD const crl_revoked_certificate* find_entry(const x509_cert& certificate) const;
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_CRL_HPP__
