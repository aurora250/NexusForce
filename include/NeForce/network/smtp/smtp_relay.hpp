#ifndef NEFORCE_NETWORK_SMTP_SMTP_RELAY_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_RELAY_HPP__

/**
 * @file smtp_relay.hpp
 * @brief SMTP 多级中继
 *
 * 邮件投递与中继，可直接投递到配置的 smarthost，也可按收件人域查询 MX 并逐个主机尝试。
 */

#include "NeForce/network/smtp/smtp_queue.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

/**
 * @class smtp_relay
 * @brief SMTP 多级中继
 *
 * 投递策略：
 * - 配置 `smarthost` 时，所有邮件直接提交给 smarthost
 * - 未配置时，按收件人域查询 MX，按优先级从低到高尝试，同优先级主机轮转
 * - 队列条目带有 `next_hop` 时优先投递到该下一跳，失败后可回退到 smarthost
 *
 * @note smarthost 为 IP 字面量时不进行 SNI 与证书主机名校验；建议使用域名并配置可用的 DNS 解析器
 * @warning 仅含 `Cc`/`Bcc` 收件人的域会将该域收件人提升为信封 `To`
 */
class NEFORCE_API smtp_relay final {
public:
    /**
     * @struct config
     * @brief SMTP 中继配置
     */
    struct config {
        string hostname{"localhost"};                            ///< 本地主机名，用于 EHLO
        string smarthost;                                        ///< 可选 smarthost，空表示按 MX 直接投递
        ports port{ports::smtp};                                 ///< SMTP 服务器端口
        smtp_client::tls_mode mode{smtp_client::tls_mode::none}; ///< TLS 模式
        milliseconds timeout{30000};                             ///< SMTP 命令与数据阶段超时
        smtp_queue* queue{nullptr};                              ///< 可选投递队列，空表示失败后不保留
        dns::dns_resolver* dns{nullptr};                         ///< 可选 DNS 解析器，MX 路由必需
        uint32_t max_hops{5};                                    ///< 最大中继跳数，0 无效
    };

private:
    config config_{};                     ///< 中继配置
    unique_ptr<ssl_context> ssl_context_; ///< 客户端证书上下文
    mutable mutex rotation_mutex_;        ///< 保护 MX 轮转计数
    map<string, uint32_t> rotations_;     ///< 每个收件人域的 MX 轮转计数

    NEFORCE_NODISCARD bool send_to_host(const smtp_message& message, const string& host, string& error);
    NEFORCE_NODISCARD bool send_relay(const smtp_message& message, const string& host, uint32_t hops, string& error);
    NEFORCE_NODISCARD bool deliver_mx(const smtp_message& message, string& error,
                                      optional<smtp_message>& failed_message);
    NEFORCE_NODISCARD bool route_message(const smtp_message& message, const string& next_hop, string& error,
                                         optional<smtp_message>& failed_message);
    void enqueue_failure(const smtp_message& message, const string& next_hop, const string& error);
    NEFORCE_NODISCARD size_t next_rotation(const string& domain, size_t count);

public:
    smtp_relay();

    /**
     * @brief 构造函数
     * @param cfg 中继配置
     * @throws value_exception hostname 为空、max_hops 为 0 或端口无效时抛出
     * @throws ssl_exception 启用 TLS 但 SSL 上下文创建失败时抛出
     */
    explicit smtp_relay(config cfg);

    smtp_relay(const smtp_relay&) = delete;
    smtp_relay& operator=(const smtp_relay&) = delete;
    smtp_relay(smtp_relay&&) = delete;
    smtp_relay& operator=(smtp_relay&&) = delete;

    /**
     * @brief 设置中继配置
     * @param cfg 新配置
     * @throws value_exception 配置无效时抛出
     * @throws ssl_exception 启用 TLS 但 SSL 上下文创建失败时抛出
     * @note 切换 TLS 模式会重建证书上下文
     */
    void set_config(config cfg);

    /**
     * @brief 获取当前配置
     * @return 配置常量引用
     */
    NEFORCE_NODISCARD const config& get_config() const noexcept { return config_; }

    /**
     * @brief 投递一封邮件
     * @param message 待投递邮件
     * @return 全部收件人均投递成功返回 true
     * @note 发件人为空或没有收件人的邮件会被直接拒绝
     */
    bool deliver(const smtp_message& message);

    /**
     * @brief 重试队列中到期的条目
     * @return 本次实际尝试投递的条目数量
     */
    size_t retry_once();
};

/** @} */ // SMTP

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_RELAY_HPP__
