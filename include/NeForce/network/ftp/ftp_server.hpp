#ifndef NEFORCE_NETWORK_FTP_FTP_SERVER_HPP__
#define NEFORCE_NETWORK_FTP_FTP_SERVER_HPP__

/**
 * @file ftp_server.hpp
 * @brief FTP 服务端监听器
 *
 * 提供监听、accept、会话配置、认证回调与 TLS 上下文注入。
 */

#include "NeForce/network/ftp/ftp_session.hpp"
#include "NeForce/network/tcp/tcp_acceptor.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

/**
 * @addtogroup FTP FTP
 * @{
 */

/**
 * @class ftp_server
 * @brief FTP 服务端监听器
 *
 * 本类负责把会话配置、认证回调与 TLS 上下文注入新会话。
 */
class NEFORCE_API ftp_server {
private:
    tcp_acceptor acceptor_;
    ftp_session::config session_config_{};
    ftp_session::authenticator_handler authenticator_;
    const ssl_context* tls_ctx_{nullptr};
    bool implicit_tls_{false};

public:
    ftp_server();

    ftp_server(const ftp_server&) = delete;
    ftp_server& operator=(const ftp_server&) = delete;

    ftp_server(ftp_server&&) noexcept;
    ftp_server& operator=(ftp_server&&) noexcept;

    ~ftp_server();

    /**
     * @brief 设置新会话的默认配置
     * @param cfg 会话配置
     */
    void set_session_config(ftp_session::config cfg);

    /**
     * @brief 设置新会话使用的认证回调
     * @param auth 认证回调；为空时仅允许匿名登录
     */
    void set_authenticator(ftp_session::authenticator_handler auth);

    /**
     * @brief 设置新会话使用的 TLS 上下文
     * @param ctx TLS 上下文
     * @note 上下文生命周期必须覆盖服务器与新会话
     */
    void set_tls_context(const ssl_context& ctx) noexcept;

    /**
     * @brief 是否在 accept 后立即执行 TLS 握手
     * @param enable true 表示隐式 TLS
     */
    void set_implicit_tls(bool enable) noexcept;

    /**
     * @brief 开始监听
     * @param endpoint 本地端点
     * @param backlog 连接队列长度
     * @throws socket_exception 绑定或监听失败时抛出
     */
    void listen(const ip_address& endpoint, int backlog = socket_base::max_backlog);

    /**
     * @brief 阻塞接受一个会话
     * @return 新会话
     * @throws socket_exception 接受失败时抛出
     */
    NEFORCE_NODISCARD ftp_session accept();

    /**
     * @brief 非阻塞接受一个会话
     * @return 有新连接返回会话，否则返回空
     * @throws socket_exception 接受失败时抛出
     */
    NEFORCE_NODISCARD optional<ftp_session> accept_nonblock();

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步接受一个会话
     * @param slot 取消槽
     * @return 成功返回会话，失败返回错误码
     */
    task<result<ftp_session>> async_accept(cancellation_slot slot = {});
#endif

    /**
     * @brief 设置 acceptor 非阻塞模式
     * @param enable true 表示非阻塞
     * @return 设置成功返回 true
     */
    bool set_nonblocking(bool enable) noexcept;

    /**
     * @brief 是否正在监听
     * @return 监听返回 true
     */
    NEFORCE_NODISCARD bool is_listening() const noexcept;

    /**
     * @brief 本地监听端点
     * @return 端点，未打开时返回空
     */
    NEFORCE_NODISCARD optional<ip_address> local_endpoint() const;

    /**
     * @brief 关闭监听
     */
    void close() noexcept;
};

/** @} */ // FTP

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_FTP_FTP_SERVER_HPP__
