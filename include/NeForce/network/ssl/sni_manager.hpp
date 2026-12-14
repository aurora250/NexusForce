#ifndef NEFORCE_NETWORK_SSL_SNI_MANAGER_HPP__
#define NEFORCE_NETWORK_SSL_SNI_MANAGER_HPP__

/**
 * @file sni_manager.hpp
 * @brief SNI 证书管理器
 *
 * 支持为不同域名配置不同的 SSL 证书。
 * 在 TLS 握手时根据客户端 SNI hostname 自动选择合适的 ssl_context。
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/network/ssl/ssl_context.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SSL SSL/TLS
 * @{
 */

/**
 * @class sni_manager
 * @brief SNI (Server Name Indication) 证书管理器
 *
 * 支持为不同域名配置不同的 SSL 证书。
 * 在 TLS 握手时根据客户端 SNI hostname 自动选择合适的 ssl_context。
 *
 * 使用示例：
 * @code
 * sni_manager sni;
 * sni.add_host("example.com", ssl_context(cert1, key1));
 * sni.add_host("api.example.com", ssl_context(cert2, key2));
 * sni.set_default_context(ssl_context(default_cert, default_key));
 *
 * // 在 SSL 握手回调中使用:
 * const ssl_context* ctx = sni.select_context(servername);
 * @endcode
 */
class NEFORCE_API sni_manager {
private:
    flat_unordered_map<string, ssl_context> hosts_; ///< hostname 至 SSL 上下文映射
    ssl_context default_context_;                   ///< 默认 SSL 上下文
    bool has_default_ = false;                      ///< 是否已设置默认上下文
    mutable mutex mutex_;                           ///< 保护域名证书表

public:
    sni_manager();

    /**
     * @brief 添加域名及其 SSL 上下文
     * @param hostname 域名
     * @param ctx SSL 上下文
     */
    void add_host(const string& hostname, ssl_context ctx);

    /**
     * @brief 移除域名
     * @param hostname 域名
     */
    void remove_host(const string& hostname);

    /**
     * @brief 设置默认 SSL 上下文
     * @param ctx 默认 SSL 上下文
     * @note SNI 未匹配时使用
     */
    void set_default_context(ssl_context ctx);

    /**
     * @brief 根据 SNI hostname 选择 ssl_context
     * @param server_name 客户端发送的 SNI hostname
     * @return 匹配的 ssl_context 指针，未找到返回默认上下文或 nullptr
     *
     * 匹配规则：
     * 1. 精确匹配 hostname
     * 2. 通配符匹配 *.domain.com
     * 3. 返回默认上下文
     */
    NEFORCE_NODISCARD void* select_ssl_ctx(const string& server_name) const;

    /**
     * @brief 根据 SNI hostname 选择上下文
     * @param server_name 客户端发送的 SNI hostname
     * @return 匹配的上下文指针，未匹配时返回默认上下文或 nullptr
     * @note 仅匹配一级标签；借用的指针不得与配置更新并发使用。
     */
    NEFORCE_NODISCARD const ssl_context* select_context(const string& server_name) const;

    /**
     * @brief 获取可在配置更新后继续使用的 SNI 上下文引用。
     * @param server_name 客户端 SNI 域名
     * @return 拥有所有权的上下文，未匹配且无默认项时为空
     */
    NEFORCE_NODISCARD optional<ssl_context> share_context(const string& server_name) const;

    /**
     * @brief 检查是否有指定域名的证书
     */
    NEFORCE_NODISCARD bool has_host(const string& hostname) const;

    /**
     * @brief 获取配置的域名数量
     */
    NEFORCE_NODISCARD size_t host_count() const noexcept {
        lock<mutex> guard(mutex_);
        return hosts_.size();
    }
};

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_SNI_MANAGER_HPP__
