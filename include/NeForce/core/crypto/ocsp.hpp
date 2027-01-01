#ifndef NEFORCE_CORE_CRYPTO_OCSP_HPP__
#define NEFORCE_CORE_CRYPTO_OCSP_HPP__

/**
 * @file ocsp.hpp
 * @brief OCSP 响应解析、CertID 匹配与签名验证
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/crypto/asn1.hpp"
#include "NeForce/core/crypto/digest.hpp"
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
 * @enum ocsp_response_status
 * @brief OCSP 响应状态
 */
enum class ocsp_response_status : uint8_t {
    successful = 0,        ///< 成功，携带 BasicOCSPResponse
    malformed_request = 1, ///< 请求格式错误
    internal_error = 2,    ///< 响应者内部错误
    try_later = 3,         ///< 稍后重试
    sig_required = 4,      ///< 请求需要签名
    unauthorized = 5,      ///< 请求未授权
    unknown = 6            ///< 其他未知状态
};

/**
 * @enum ocsp_certificate_status
 * @brief 单个证书的吊销状态
 */
enum class ocsp_certificate_status : uint8_t {
    good,    ///< 未吊销
    revoked, ///< 已吊销
    unknown  ///< 响应者不知道该证书
};

/**
 * @enum ocsp_responder_id_type
 * @brief 响应者标识类型
 */
enum class ocsp_responder_id_type : uint8_t {
    by_name, ///< 以响应者名称标识
    by_key   ///< 以响应者公钥散列标识
};

/**
 * @struct ocsp_cert_id
 * @brief OCSP CertID
 */
struct ocsp_cert_id {
    digest_algorithm hash_algorithm; ///< 颁发者名称与公钥散列所用摘要算法
    byte_vector issuer_name_hash;    ///< 颁发者名称 DER 的摘要
    byte_vector issuer_key_hash;     ///< 颁发者公钥比特串的摘要
    string serial_number;            ///< 规范化序列号：大写十六进制、去掉多余前导零
};

/**
 * @enum ocsp_verify_error
 * @brief OCSP 响应验证结果
 */
enum class ocsp_verify_error : uint8_t {
    ok,                 ///< 验证通过
    not_successful,     ///< responseStatus 不是 successful
    invalid_response,   ///< 响应结构无效
    nonce_missing,      ///< 要求绑定 nonce 但请求或响应缺少 nonce
    nonce_mismatch,     ///< 响应 nonce 与请求不一致
    bad_signature,      ///< 响应签名无效
    untrusted_responder ///< 响应签名有效但 responder 证书不受信任
};

/**
 * @struct ocsp_verify_result
 * @brief OCSP 响应验证结果
 */
struct ocsp_verify_result {
    ocsp_verify_error error; ///< 错误类别
    string message;          ///< 可读描述

    NEFORCE_NODISCARD explicit operator bool() const noexcept { return error == ocsp_verify_error::ok; }
};


/**
 * @class ocsp_request
 * @brief 不可变 OCSP 请求
 *
 * 支持构造携带 nonce 的单证书请求、解析 DER/PEM 请求并访问 CertID 与 nonce。
 */
class NEFORCE_API ocsp_request {
public:
    /**
     * @brief 构造空请求
     */
    ocsp_request() noexcept;

    /**
     * @brief 为一张证书构造 OCSP 请求
     * @param certificate 被查询证书
     * @param issuer 该证书的颁发者证书
     * @param hash CertID 使用的摘要算法，默认 SHA-256
     * @return 请求，证书或颁发者无效、或摘要算法不受支持时返回空
     */
    NEFORCE_NODISCARD static optional<ocsp_request> create(const x509_cert& certificate, const x509_cert& issuer,
                                                           digest_algorithm hash = digest_algorithm::sha256);

    /**
     * @brief 解析 DER 编码的 OCSPRequest
     * @param der DER 数据
     * @return 请求，结构非法、携带 optionalSignature 或尾随字节时返回空
     */
    NEFORCE_NODISCARD static optional<ocsp_request> parse(const_byte_view der);

    /**
     * @brief 解析 PEM 编码的 OCSP 请求
     * @param pem PEM 文本
     * @return 请求，分块标签不是 OCSP REQUEST 或内容非法时返回空
     */
    NEFORCE_NODISCARD static optional<ocsp_request> parse_pem(string_view pem);

    /**
     * @brief 判断请求是否有效
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 导出 DER 编码
     * @note 解析得到的请求在设置新 nonce 后会重新编码
     */
    NEFORCE_NODISCARD byte_vector der() const;

    /**
     * @brief 获取请求中的 CertID 列表
     */
    NEFORCE_NODISCARD vector<ocsp_cert_id> cert_ids() const;

    /**
     * @brief 获取请求 nonce
     * @return nonce 字节；未携带时返回空视图
     */
    NEFORCE_NODISCARD const_byte_view nonce() const noexcept;

    /**
     * @brief 是否携带 nonce
     */
    NEFORCE_NODISCARD bool has_nonce() const noexcept;

    /**
     * @brief 设置请求 nonce
     * @param nonce nonce 字节，长度必须为 1 到 64 字节
     * @return 设置成功返回 true
     */
    bool set_nonce(const_byte_view nonce);

private:
    struct impl;
    shared_ptr<impl> impl_;

    static unique_ptr<impl> parse_request(const_byte_view der);
    static byte_vector encode_request(const impl& data);
};

/**
 * @struct ocsp_single_response
 * @brief OCSP 单个证书的状态响应
 */
struct NEFORCE_API ocsp_single_response {
    ocsp_cert_id cert_id;                     ///< 被查询证书标识
    ocsp_certificate_status status;           ///< 吊销状态
    system_clock::time_point this_update;     ///< 本响应的生效时间
    system_clock::time_point next_update;     ///< 本响应的下一次更新时间，未携带时为零值时间点
    bool has_next_update;                     ///< 是否携带 nextUpdate
    system_clock::time_point revocation_time; ///< 吊销时间，仅 revoked 状态有效
    bool has_revocation_time;                 ///< revocation_time 是否有效
    bool has_revocation_reason;               ///< 是否携带吊销原因
    uint32_t revocation_reason;               ///< CRLReason 枚举值，未携带时为 0
    bool has_unknown_critical_extension;      ///< 是否携带无法识别的 critical 扩展

    /**
     * @brief 判断本响应在指定时刻是否处于有效期内
     * @param now 参考时刻
     * @return now 不早于 thisUpdate 且不晚于 nextUpdate 时返回 true
     */
    NEFORCE_NODISCARD bool is_time_valid(system_clock::time_point now) const noexcept;
};


/**
 * @class ocsp_response
 * @brief 不可变 OCSP 响应
 *
 * 支持 DER 与 PEM 编码的 OCSPResponse，解析 BasicOCSPResponse 的响应者标识、
 * 单个证书状态、签名与响应内嵌入的响应者证书，并提供 CertID 匹配与签名验证。
 */
class NEFORCE_API ocsp_response {
public:
    /**
     * @brief 构造无效响应
     */
    ocsp_response() noexcept;

    /**
     * @brief 解析 DER 编码的 OCSPResponse
     * @param der DER 数据
     * @return 响应，结构非法、尾随字节、重复字段或未知 BasicOCSPResponse 类型时返回空
     */
    NEFORCE_NODISCARD static optional<ocsp_response> parse(const_byte_view der);

    /**
     * @brief 解析 PEM 编码的 OCSP 响应
     * @param pem PEM 文本
     * @return 响应，分块标签不是 OCSP RESPONSE 或内容非法时返回空
     */
    NEFORCE_NODISCARD static optional<ocsp_response> parse_pem(string_view pem);

    /**
     * @brief 判断是否解析成功
     * @note 返回 true 只表示响应结构合法，不代表 responseStatus 为 successful
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 判断响应状态是否为 successful 且携带可用的 BasicOCSPResponse
     */
    NEFORCE_NODISCARD bool is_successful() const noexcept;

    /**
     * @brief 导出 DER 编码
     */
    NEFORCE_NODISCARD byte_vector der() const;

    /**
     * @brief 获取原始 DER 视图
     */
    NEFORCE_NODISCARD const_byte_view raw() const noexcept;

    /**
     * @brief 获取响应状态
     */
    NEFORCE_NODISCARD ocsp_response_status status() const noexcept;

    /**
     * @brief 获取响应生成时间 producedAt
     */
    NEFORCE_NODISCARD system_clock::time_point produced_at() const;

    /**
     * @brief 获取响应者标识类型
     */
    NEFORCE_NODISCARD ocsp_responder_id_type responder_id_type() const noexcept;

    /**
     * @brief 获取按名称标识的响应者 Name DER
     * @return by_name 时返回完整 Name DER，by_key 或无效响应返回空视图
     */
    NEFORCE_NODISCARD const_byte_view responder_name() const noexcept;

    /**
     * @brief 获取按公钥标识的响应者 KeyHash
     * @return by_key 时返回 KeyHash 字节，by_name 或无效响应返回空视图
     */
    NEFORCE_NODISCARD const_byte_view responder_key_hash() const noexcept;

    /**
     * @brief 获取全部单个证书状态响应
     */
    NEFORCE_NODISCARD vector<ocsp_single_response> responses() const;

    /**
     * @brief 获取响应中嵌入的证书
     */
    NEFORCE_NODISCARD vector<x509_cert> certificates() const;

    /**
     * @brief 判断响应是否携带无法识别或无法处理的 critical 扩展
     */
    NEFORCE_NODISCARD bool has_unknown_critical_extension() const noexcept;

    /**
     * @brief 查找与证书及其颁发者匹配的单个状态响应
     * @param certificate 被查询证书
     * @param issuer 该证书的颁发者证书
     * @return 匹配的 SingleResponse，无匹配、响应结构无效或存在相互矛盾的重复 CertID 时返回空
     */
    NEFORCE_NODISCARD optional<ocsp_single_response> find_status(const x509_cert& certificate,
                                                                 const x509_cert& issuer) const;

    /**
     * @brief 判断响应是否对同一 CertID 断言相互矛盾的状态
     * @return 同一 CertID 出现两个及以上不同证书状态时返回 true
     *
     * RFC 6960 未定义重复 CertID 的合并语义，验签方必须拒绝此类响应而不是任选其一。
     */
    NEFORCE_NODISCARD bool has_contradictory_responses() const noexcept;

    /**
     * @brief 验证响应签名
     * @param issuer 被查询证书的颁发者证书
     * @return 签名由 issuer 直接产生，或由 issuer 签发且
     *         带 id-kp-OCSPSigning 的 delegated responder 证书产生时返回 true
     *
     * 仅验证签名与 delegated 证书的签发关系、有效期、EKU 与关键扩展，
     * 不检查单个响应的时间有效性，也不检查响应是否匹配特定证书。
     */
    NEFORCE_NODISCARD bool verify_signature(const x509_cert& issuer) const;

    /**
     * @brief 使用显式受信任证书集合验证响应签名
     * @param issuer 被查询证书的颁发者证书
     * @param trusted_certificates 显式信任库/允许列表
     * @return 签名由 issuer 直接产生、由 issuer 签发的 delegated responder 产生，或 responder
     *         证书链可锚定到 trusted_certificates 时返回 true
     *
     * responder 证书必须携带 id-kp-OCSPSigning EKU 与 keyUsage digitalSignature 且处于有效期内，
     * 不要求 id-pkix-ocsp-nocheck。
     */
    NEFORCE_NODISCARD bool verify_signature(const x509_cert& issuer,
                                            const vector<x509_cert>& trusted_certificates) const;

    /**
     * @brief 获取响应携带的 nonce
     * @return nonce 字节，未携带时返回空视图
     */
    NEFORCE_NODISCARD const_byte_view nonce() const noexcept;

    /**
     * @brief 是否携带 nonce
     */
    NEFORCE_NODISCARD bool has_nonce() const noexcept;

    /**
     * @brief 验证响应与请求的对应关系 nonce 以及响应签名
     * @param request 原始请求
     * @param issuer 被查询证书的颁发者证书
     * @param require_nonce 是否强制要求 nonce 绑定
     * @return 验证结果
     * @note 不检查 SingleResponse 的时间有效性
     */
    NEFORCE_NODISCARD ocsp_verify_result verify_response(const ocsp_request& request, const x509_cert& issuer,
                                                         bool require_nonce = false) const;

    /**
     * @brief 使用显式受信任证书集合验证响应与请求
     * @param request 原始请求
     * @param issuer 被查询证书的颁发者证书
     * @param trusted_certificates 显式信任库/允许列表
     * @param require_nonce 是否强制要求 nonce 绑定
     * @return 验证结果
     */
    NEFORCE_NODISCARD ocsp_verify_result verify_response(const ocsp_request& request, const x509_cert& issuer,
                                                         const vector<x509_cert>& trusted_certificates,
                                                         bool require_nonce = false) const;

private:
    struct impl;
    shared_ptr<const impl> impl_;

    static unique_ptr<impl> parse_ocsp_response(const_byte_view der);

    NEFORCE_NODISCARD bool responder_id_matches(const x509_cert& certificate) const;
    NEFORCE_NODISCARD optional<x509_cert> responder_certificate() const;
    NEFORCE_NODISCARD bool verify_signature_with(const x509_cert& signer) const;
    NEFORCE_NODISCARD bool verify_signature_with_trust(const x509_cert& issuer,
                                                       const vector<x509_cert>& trusted_certificates) const;
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_OCSP_HPP__
