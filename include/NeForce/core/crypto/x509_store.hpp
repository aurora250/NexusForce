#ifndef NEFORCE_CORE_CRYPTO_X509_STORE_HPP__
#define NEFORCE_CORE_CRYPTO_X509_STORE_HPP__

/**
 * @file x509_store.hpp
 * @brief 信任库与证书链校验
 */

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
    unsupported_algorithm      ///< 不支持的算法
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
 * @class x509_store
 * @brief 可信 CA 集合与链校验器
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
     * @brief 从文件加载证书
     * @param path 文件路径
     * @return 至少加载一张证书时返回 true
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
     * @return 至少加载一张证书时返回 true
     */
    NEFORCE_NODISCARD bool load_default_paths();

    NEFORCE_NODISCARD size_t size() const noexcept;

    /**
     * @brief 校验证书链
     * @param chain 叶证书在前，根证书可缺省
     * @param hostname 期望主机名；为空表示不做名称校验
     * @return 校验结果
     */
    NEFORCE_NODISCARD x509_verify_result verify(const vector<x509_cert>& chain, string_view hostname) const;

private:
    vector<x509_cert> certificates_;
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_X509_STORE_HPP__
