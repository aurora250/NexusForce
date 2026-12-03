#ifndef NEFORCE_NETWORK_SMTP_SMTP_SERVER_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_SERVER_HPP__

/**
 * @file smtp_server.hpp
 * @brief SMTP 服务端
 *
 * 提供监听、accept、worker、隐式 TLS、STARTTLS 上下文、会话并发限额、
 * SCRAM/OAUTH 认证回调与运行指标钩子。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/network/smtp/smtp_session.hpp"
#include "NeForce/network/tcp/tcp_server.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

/**
 * @struct smtp_server_metrics
 * @brief SMTP 服务器运行指标快照
 */
struct NEFORCE_API smtp_server_metrics {
    size_t accepted{0};      ///< 已接收的邮件数
    size_t rejected{0};      ///< 被过滤策略拒绝的邮件数
    size_t sessions{0};      ///< 累计建立的会话数
    size_t active{0};        ///< 当前活跃会话数
    size_t auth_failures{0}; ///< 认证失败次数
};

/**
 * @class smtp_server
 * @brief SMTP 服务端
 */
class NEFORCE_API smtp_server final : public tcp_server_base {
public:
    /**
     * @struct config
     * @brief 服务器与会话配置
     */
    struct config {
        smtp_session::config session; ///< 每会话配置
        size_t max_sessions{256};     ///< 最大并发会话数
    };

    /**
     * @brief 指标回调
     * @param metrics 当前指标快照
     */
    using metrics_handler = function<void(const smtp_server_metrics& metrics)>;

private:
    config config_;
    ssl_context tls_ctx_{ssl_method::tls_server};
    bool implicit_tls_{false};
    smtp_session::authenticator_handler authenticator_;
    smtp_session::scram_credentials_provider scram_provider_;
    smtp_session::oauth_validator oauth_validator_;
    smtp_session::message_handler message_handler_;
    smtp_session::message_filter message_filter_;
    metrics_handler metrics_handler_;
    atomic<size_t> active_sessions_{0};
    atomic<size_t> accepted_messages_{0};
    atomic<size_t> rejected_messages_{0};
    atomic<size_t> total_sessions_{0};
    atomic<size_t> auth_failures_{0};

    void create_acceptor(const ip_address& endpoint, int backlog) override;
    optional<unique_ptr<tcp_socket>> accept_one() override;
    bool prepare_client(tcp_socket& client) override;
    void handle_client(unique_ptr<tcp_socket> client) override;
    NEFORCE_NODISCARD smtp_server_metrics snapshot_metrics() const noexcept;
    void notify_metrics() noexcept;

public:
    /**
     * @brief 构造函数
     * @param port 监听端口
     * @param ctx 异步执行上下文
     * @param worker_count 工作线程数
     */
    explicit smtp_server(ports port, reactor& ctx, size_t worker_count = 0);

    smtp_server(const smtp_server&) = delete;
    smtp_server& operator=(const smtp_server&) = delete;

    /**
     * @brief 设置服务器配置
     * @param cfg 配置
     * @return 服务器未运行时返回 true
     */
    bool set_config(config cfg);

    /**
     * @brief 设置 TLS 上下文
     * @param ctx SSL 服务端上下文
     * @return 设置成功返回 true
     */
    bool set_tls_context(ssl_context ctx);

    /**
     * @brief 是否启用隐式 TLS
     * @param enable true 表示 accept 后立即 TLS 握手
     * @return 未运行时返回 true
     */
    bool set_implicit_tls(bool enable) noexcept;

    /**
     * @brief 设置 PLAIN/LOGIN 认证回调
     * @param auth 认证回调
     */
    void set_authenticator(smtp_session::authenticator_handler auth) noexcept;

    /**
     * @brief 设置 SCRAM-SHA-256 凭据回调
     * @param provider 凭据回调
     */
    void set_scram_credentials_provider(smtp_session::scram_credentials_provider provider) noexcept;

    /**
     * @brief 设置 OAUTHBEARER/XOAUTH2 token 验证回调
     * @param validator 验证回调
     */
    void set_oauth_validator(smtp_session::oauth_validator validator) noexcept;

    /**
     * @brief 设置邮件提交回调
     * @param handler 提交回调
     */
    void set_message_handler(smtp_session::message_handler handler) noexcept;

    /**
     * @brief 设置邮件安全过滤回调
     * @param filter 过滤回调
     */
    void set_message_filter(smtp_session::message_filter filter) noexcept;

    /**
     * @brief 设置运行指标回调
     * @param handler 指标回调，为空时关闭指标上报
     */
    void set_metrics_handler(metrics_handler handler) noexcept;

    /**
     * @brief 启动服务器
     * @param backlog 监听队列长度
     * @return 成功返回 true
     */
    bool start(int backlog = socket_base::max_backlog) noexcept override;

    /**
     * @brief 当前并发会话数
     * @return 会话数
     */
    NEFORCE_NODISCARD size_t active_sessions() const noexcept;

    /**
     * @brief 读取当前运行指标快照
     * @return 指标快照
     */
    NEFORCE_NODISCARD smtp_server_metrics metrics() const noexcept;
};

/** @} */ // SMTP

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_SERVER_HPP__
