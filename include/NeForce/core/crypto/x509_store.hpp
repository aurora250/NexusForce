#ifndef NEFORCE_CORE_CRYPTO_X509_STORE_HPP__
#define NEFORCE_CORE_CRYPTO_X509_STORE_HPP__

/**
 * @file x509_store.hpp
 * @brief 信任库与证书链校验
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/crypto/crl.hpp"
#include "NeForce/core/crypto/ocsp.hpp"
#include "NeForce/core/crypto/x509.hpp"
#include "NeForce/core/file/path.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @enum x509_verify_error
 * @brief 证书链校验结果
 */
enum class x509_verify_error : uint8_t {
    ok,                        ///< 通过
    expired,                   ///< 已过期
    not_yet_valid,             ///< 尚未生效
    untrusted_root,            ///< 无可信根
    bad_signature,             ///< 签名无效
    invalid_chain,             ///< 链结构非法
    hostname_mismatch,         ///< 主机名不匹配
    missing_basic_constraints, ///< CA 缺少 basicConstraints
    revoked,                   ///< 已吊销
    unsupported_algorithm,     ///< 不支持的算法
    distrusted                 ///< 证书位于 distrust 列表
};

/**
 * @struct x509_verify_result
 * @brief 校验结果
 */
struct x509_verify_result {
    x509_verify_error error; ///< 错误类别
    string message;          ///< 可读描述

    NEFORCE_NODISCARD explicit operator bool() const noexcept { return error == x509_verify_error::ok; }
};

/**
 * @enum x509_revocation_mode
 * @brief 吊销信息不可用时的处理策略
 */
enum class x509_revocation_mode : uint8_t {
    best_effort, ///< 忽略无法验证或已过期的 CRL/OCSP 响应
    strict, ///< 存在适用于该证书的吊销信息但已过期、签名无效、携带不支持的扩展、delta CRL缺少匹配的 base 且无更新完整 CRL 可覆盖、或 CRL 仅覆盖部分吊销原因时校验失败
    require ///< 在 strict 基础上要求目标叶子证书存在可验证且适用的 CRL 或 OCSP 非吊销证明，无可验证证明时校验失败
};

/**
 * @struct x509_load_statistics
 * @brief 信任库加载统计与容错信息
 */
struct x509_load_statistics {
    size_t certificates_seen{0};  ///< 尝试解析的证书数量
    size_t loaded{0};             ///< 成功加入信任库的证书数量
    size_t parse_failures{0};     ///< 解析失败的证书数量
    size_t enumeration_errors{0}; ///< 枚举证书存储失败次数
    size_t store_errors{0};       ///< 打开/关闭证书存储失败次数
    size_t file_errors{0};        ///< 证书文件打开/读取失败次数
    bool complete{true};          ///< 是否无错误地完成枚举/读取
};


/**
 * @class x509_store
 * @brief 可信 CA 集合、distrust 列表与链校验器
 */
class NEFORCE_API x509_store {
public:
    x509_store();

    /**
     * @brief 添加受信任证书
     * @param certificate 证书
     */
    void add_certificate(x509_cert certificate);

    /**
     * @brief 添加不受信任证书
     * @param certificate 证书
     *
     * 按 DER 全等匹配，重复添加同一证书不会增加计数，distrust 优先于 trust。
     */
    void add_distrusted_certificate(const x509_cert& certificate);

    /**
     * @brief 清空不受信任证书列表
     */
    void clear_distrusted_certificates() noexcept;

    /**
     * @brief 获取不受信任证书数量
     */
    NEFORCE_NODISCARD size_t distrusted_count() const noexcept;

    /**
     * @brief 判断证书是否位于不受信任列表
     * @param certificate 证书
     * @return 证书与列表中某项 DER 全等时返回 true
     */
    NEFORCE_NODISCARD bool is_distrusted(const x509_cert& certificate) const;

    /**
     * @brief 从文件加载证书
     * @param path 文件路径
     * @return 至少加载一张证书时返回 true
     *
     * 格式错误的 PEM 块会被跳过。
     */
    NEFORCE_NODISCARD bool load_file(path path);

    /**
     * @brief 从目录加载所有 .pem/.crt/.cer 文件
     * @param path 目录路径
     * @return 至少加载一张证书时返回 true
     */
    NEFORCE_NODISCARD bool load_directory(path path);

    /**
     * @brief 加载系统根证书
     * @param statistics 可选的统计输出，枚举/解析失败会被记录
     * @return 至少加载一张证书时返回 true
     */
    NEFORCE_NODISCARD bool load_default_paths(x509_load_statistics* statistics = nullptr);

    NEFORCE_NODISCARD size_t size() const noexcept;

    /**
     * @brief 添加吊销列表
     * @param value CRL
     */
    void add_crl(crl value);

    /**
     * @brief 从文件加载吊销列表
     * @param path 文件路径
     * @return 至少加载一张 CRL 时返回 true
     *
     * 文件为 PEM 时逐个解析 X509 CRL 分块，否则按 DER 解析。
     */
    NEFORCE_NODISCARD bool load_crl_file(path path);

    /**
     * @brief 添加 OCSP 响应
     * @param value OCSP 响应
     */
    void add_ocsp_response(ocsp_response value);

    /**
     * @brief 从文件加载 OCSP 响应
     * @param path 文件路径
     * @return 成功解析响应时返回 true
     *
     * 文件为 PEM 时按 OCSP RESPONSE 分块解析，否则按 DER 解析。
     */
    NEFORCE_NODISCARD bool load_ocsp_response_file(path path);

    /**
     * @brief 设置吊销信息不可用时的处理策略
     * @param mode 处理策略
     */
    void set_revocation_mode(x509_revocation_mode mode) noexcept;

    /**
     * @brief 获取吊销信息处理策略
     */
    NEFORCE_NODISCARD x509_revocation_mode revocation_mode() const noexcept;

    /**
     * @brief 获取已加载的 CRL 数量
     */
    NEFORCE_NODISCARD size_t crl_count() const noexcept;

    /**
     * @brief 获取已加载的 OCSP 响应数量
     */
    NEFORCE_NODISCARD size_t ocsp_response_count() const noexcept;

    /**
     * @brief 添加受信任的 OCSP responder 证书
     * @param certificate responder 证书或用于验证 responder 证书链的 CA 证书
     * @note 用于接受非被查询证书 issuer 签发的 delegated responder，未加入列表的第三方 responder 仍会被拒绝
     */
    void add_ocsp_responder_certificate(x509_cert certificate);

    /**
     * @brief 获取受信任 OCSP responder 证书数量
     */
    NEFORCE_NODISCARD size_t ocsp_responder_count() const noexcept;

    /**
     * @brief 使用信任库与 responder 允许列表验证 OCSP 响应签名
     * @param response OCSP 响应
     * @param issuer 被查询证书的颁发者证书
     * @return 验证结果
     */
    NEFORCE_NODISCARD x509_verify_result verify_ocsp_response_signature(const ocsp_response& response,
                                                                        const x509_cert& issuer) const;

    /**
     * @brief 从信任库查找并验证证书的签发者
     * @param certificate 待查找签发者的证书
     * @return 找到信任库中主题匹配、能验证证书签名且满足 CA 用途的签发者时返回该证书
     */
    NEFORCE_NODISCARD optional<x509_cert> find_issuer(const x509_cert& certificate) const;

    /**
     * @brief 校验证书链
     * @param chain 叶证书在前，根证书可缺省
     * @param hostname 期望主机名，为空表示不做名称校验
     * @param max_depth 最大中间证书数量，0 表示只接受信任锚直接签发的叶证书
     * @param purpose 期望的证书用途，默认 x509_purpose::any 表示不限定用途
     * @return 校验结果
     *
     * 显式信任锚豁免 basicConstraints 与 keyUsage 检查，
     * 但其 pathLenConstraint、nameConstraints 与 extendedKeyUsage 仍作用于其下的证书。
     * 主机名校验只匹配 subjectAltName 的 dNSName，不回退 commonName。
     * 链中出现 distrust 列表内的证书时返回 x509_verify_error::distrusted，且 distrust 优先于 trust。
     * 为兼容现实 trust anchor，解析阶段接受 serial=0，但路径验证只允许显式 trust anchor 使用 serial=0，
     * 非 trust anchor 叶子或中间 CA 的 serial=0 返回 invalid_chain。
     */
    NEFORCE_NODISCARD x509_verify_result verify(const vector<x509_cert>& chain, string_view hostname,
                                                size_t max_depth = 8, x509_purpose purpose = x509_purpose::any) const;

    /**
     * @brief 使用指定时间点校验证书链
     * @param chain 叶证书在前，根证书可缺省
     * @param hostname 期望主机名，为空表示不做名称校验
     * @param now 校验使用的当前时间
     * @param max_depth 最大中间证书数量，0 表示只接受信任锚直接签发的叶证书
     * @param purpose 期望的证书用途，默认 x509_purpose::any
     * @return 校验结果
     *
     * 语义与 verify 相同，但证书有效期与吊销信息的时间判断使用调用方给定的时间点。
     */
    NEFORCE_NODISCARD x509_verify_result verify_at(const vector<x509_cert>& chain, string_view hostname,
                                                   system_clock::time_point now, size_t max_depth = 8,
                                                   x509_purpose purpose = x509_purpose::any) const;

private:
    vector<x509_cert> certificates_;
    vector<x509_cert> distrusted_;
    vector<x509_cert> ocsp_responders_;
    vector<crl> crls_;
    vector<ocsp_response> ocsp_responses_;
    x509_revocation_mode revocation_mode_{x509_revocation_mode::best_effort};
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_X509_STORE_HPP__
