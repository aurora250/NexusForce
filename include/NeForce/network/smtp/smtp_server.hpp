#ifndef NEFORCE_NETWORK_SMTP_SMTP_SERVER_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_SERVER_HPP__

/**
 * @file smtp_server.hpp
 * @brief SMTP 服务端
 *
 * 提供监听、accept、worker、隐式 TLS、STARTTLS 上下文、会话并发限额。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/network/smtp/smtp_session.hpp"
#include "NeForce/network/tcp/tcp_server.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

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

private:
    config config_;
    ssl_context tls_ctx_{ssl_method::tls_server};
    bool implicit_tls_{false};
    smtp_session::authenticator_handler authenticator_;
    smtp_session::message_handler message_handler_;
    smtp_session::message_filter message_filter_;
    atomic<size_t> active_sessions_{0};

    void create_acceptor(const ip_address& endpoint, int backlog) override;
    optional<unique_ptr<tcp_socket>> accept_one() override;
    bool prepare_client(tcp_socket& client) override;
    void handle_client(unique_ptr<tcp_socket> client) override;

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
     * @brief 设置认证回调
     * @param auth 认证回调
     */
    void set_authenticator(smtp_session::authenticator_handler auth) noexcept;

    /**
     * @brief 设置邮件提交回调
     * @param handler 提交回调
     */
    void set_message_handler(smtp_session::message_handler handler) noexcept;

    /**
     * @brief 设置邮件安全过滤回调
     * @param filter 过滤回调（SPF/DKIM/DMARC/反垃圾）
     */
    void set_message_filter(smtp_session::message_filter filter) noexcept;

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
};

/** @} */ // SMTP

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_SERVER_HPP__
