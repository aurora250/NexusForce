#ifndef NEFORCE_NETWORK_SSL_SSL_EXCEPTION_HPP__
#define NEFORCE_NETWORK_SSL_SSL_EXCEPTION_HPP__

/**
 * @file ssl_exception.hpp
 * @brief SSL异常类和错误类别
 *
 * 此文件提供了SSL操作的异常类型和OpenSSL错误码到错误类别的映射。
 */

#include "NeForce/network/util/network_exception.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup ErrorCode 错误码
 * @{
 */

/**
 * @class ssl_error_category
 * @brief OpenSSL错误类别
 *
 * 将OpenSSL错误码映射为可读的错误描述信息。
 */
class NEFORCE_API ssl_error_category final : public error_category {
public:
    /**
     * @brief 获取错误类别名称
     */
    NEFORCE_NODISCARD const char* name() const noexcept override { return "ssl"; }

    /**
     * @brief 获取错误码对应的描述信息
     * @param ev OpenSSL错误码
     * @return 错误描述字符串
     *
     * 错误码为0时返回空字符串。
     */
    NEFORCE_NODISCARD string message(int32_t ev) const override;
};

/**
 * @brief 获取SSL错误类别单例
 * @return SSL错误类别引用
 */
NEFORCE_API const error_category& ssl_category() noexcept;


/**
 * @enum tls_errc
 * @brief TLS 错误码
 */
enum class tls_errc : int32_t {
    protocol_error = 1,      ///< 协议错误
    unexpected_message,      ///< 意外的握手消息
    decode_error,            ///< 解码错误
    decrypt_error,           ///< 解密错误
    bad_record_mac,          ///< 记录认证失败
    record_overflow,         ///< 记录超长
    handshake_failure,       ///< 握手失败
    bad_certificate,         ///< 证书非法
    certificate_expired,     ///< 证书过期
    unknown_ca,              ///< 未知 CA
    hostname_mismatch,       ///< 主机名不匹配
    no_application_protocol, ///< ALPN 无匹配协议
    unsupported_version,     ///< 不支持的协议版本
    unsupported_cipher,      ///< 不支持的密码套件
    unsupported_group,       ///< 不支持的密钥交换组
    would_block,             ///< 需要重试
    closed                   ///< 连接已关闭
};

/**
 * @class tls_error_category
 * @brief 原生 TLS 错误类别
 */
class NEFORCE_API tls_error_category final : public error_category {
public:
    /**
     * @brief 获取错误类别名称
     */
    NEFORCE_NODISCARD const char* name() const noexcept override { return "tls"; }

    /**
     * @brief 获取错误码描述
     * @param ev 错误码
     * @return 错误描述字符串
     */
    NEFORCE_NODISCARD string message(int32_t ev) const override;
};

/**
 * @brief 获取原生 TLS 错误类别单例
 */
NEFORCE_API const error_category& tls_category() noexcept;

/** @} */ // ErrorCode

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct ssl_exception
 * @brief SSL操作异常
 */
struct NEFORCE_API ssl_exception final : network_exception {
    /**
     * @brief 获取OpenSSL错误队列中的最后一个错误码（不弹出）
     * @return error_code
     */
    static error_code last_ssl_error() noexcept;

    /**
     * @brief 获取原生 TLS 后端的最后一个错误码
     * @return error_code
     */
    static error_code last_tls_error() noexcept;

    /**
     * @brief 错误信息构造函数
     * @param info 错误描述信息
     *
     * 错误码自动从 OpenSSL 错误队列获取。
     */
    explicit ssl_exception(const string& info = "SSL Operation Failed.") noexcept :
    network_exception(info.data(), last_ssl_error()) {}

    /**
     * @brief 错误码构造函数
     * @param code OpenSSL错误码
     */
    explicit ssl_exception(const int code) :
    network_exception(ssl_category().message(code), error_code(code, ssl_category())) {}

    /**
     * @brief 构造函数
     * @param info 错误描述信息
     * @param code OpenSSL错误码
     */
    explicit ssl_exception(const string& info, const int code) noexcept :
    network_exception(info.data(), error_code(code, ssl_category())) {}

    explicit ssl_exception(const exception& e) :
    network_exception(e) {}

    ~ssl_exception() override = default;

    NEFORCE_NODISCARD const char* type() const noexcept override { return "ssl_exception"; }
};

/** @} */ // Exceptions

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_SSL_EXCEPTION_HPP__
