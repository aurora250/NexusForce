#ifndef NEFORCE_NETWORK_HTTP_HTTP_SERVER_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_SERVER_HPP__

/**
 * @file http_server.hpp
 * @brief HTTP/HTTPS服务器实现
 *
 * 此文件提供了完整的HTTP/HTTPS服务器实现，支持路由、会话管理、
 * WebSocket升级、SSL/TLS加密等功能。
 *
 * 主要功能：
 * - HTTP/HTTPS服务器
 * - 路由管理（RESTful风格）
 * - 会话管理
 * - WebSocket支持
 * - SSL/TLS加密
 * - 请求转发
 * - 自动会话清理
 * - 大请求处理
 */

#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/core/sync/shared_mutex.hpp"
#include "NeForce/network/http/websocket/websocket.hpp"
#include "NeForce/network/http/http_constants.hpp"
#include "NeForce/network/http/http_router.hpp"
#include "NeForce/network/http/session_store.hpp"
#include "NeForce/network/ssl/sni_manager.hpp"
#include "NeForce/network/tcp/tcp_server.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

class http2_connection;


/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @class http_server
 * @brief HTTP/HTTPS服务器类
 *
 * 提供完整的HTTP/HTTPS服务器功能，包括请求解析、路由分发、
 * 会话管理、WebSocket升级等。
 *
 * 使用示例：
 * @code
 * // HTTP服务器
 * http_server server(ports{8080});
 *
 * // 设置路由
 * server.router().get("/", [](http_request& req, http_response& res) {
 *     res.status = http_status::ok;
 *     res.body = "<h1>Hello World</h1>";
 *     res.set_content_type(http_content::HTML_TEXT());
 * });
 *
 * server.router().get("/api/users", [](http_request& req, http_response& res) {
 *     res.status = http_status::ok;
 *     res.body = R"({"users": [{"id": 1, "name": "John"}]})";
 *     res.set_content_type(http_content::JSON_APP());
 * });
 *
 * // WebSocket路由
 * server.websocket().route("/ws", [](websocket_server::session_ptr session) {
 *     session->set_message_handler([](const string& msg, websocket_opcode opcode) {
 *         session->send("Echo: " + msg);
 *     });
 * });
 *
 * // 启动服务器
 * server.start();
 * @endcode
 *
 * @warning `trust_proxy_headers` 默认为 false，仅在受信反向代理之后启用，否则 `X-Forwarded-For` 可被客户端伪造
 */
class NEFORCE_API http_server {
public:
    using socket_type = tcp_socket; ///< Socket类型

    /**
     * @struct session_manager
     * @brief 会话管理器
     *
     * 管理所有HTTP会话，包括创建、查找、删除和过期清理。
     */
    struct NEFORCE_API session_manager {
        using session_ptr = shared_ptr<http_session>;

        unordered_map<string, session_ptr> sessions_; ///< 会话存储
        mutable shared_mutex mutex_;                  ///< 会话表锁
        mutex cleanup_mutex_;                         ///< 清理线程锁
        condition_variable cv_;                       ///< 条件变量
        atomic<bool> cleanup_running_;                ///< 清理线程运行标志
        thread cleanup_thread_;                       ///< 清理线程
        seconds cleanup_interval_{300};               ///< 清理间隔
        size_t max_sessions_{10000};                  ///< 最大会话数

        session_manager();
        ~session_manager();

        session_manager(const session_manager&) = delete;
        session_manager& operator=(const session_manager&) = delete;

        session_manager(session_manager&&) noexcept = delete;
        session_manager& operator=(session_manager&&) noexcept = delete;

        session_ptr acquire_session(const string& session_id, bool create = true);
        http_session* get_session(const string& session_id, bool create = true);
        string regenerate_session(http_session& session);
        void remove_session(const string& session_id) noexcept;
        void cleanup_expired_sessions();
        bool session_exists(const string& session_id) const noexcept;

        size_t session_count() const noexcept;
        void set_cleanup_interval(seconds interval) noexcept;
        void set_max_sessions(size_t max) noexcept;
    };

private:
    reactor* ctx_{nullptr};                               ///< 异步 I/O 执行上下文
    unique_ptr<tcp_server_base> server_;                  ///< TCP/SSL服务器
    vector<shared_ptr<http2_connection>> h2_connections_; ///< 活跃的HTTP/2连接
    mutable mutex h2c_mutex_;                             ///< 保护h2c列表
    http_router router_;                                  ///< HTTP路由器
    websocket_server ws_server_;                          ///< WebSocket服务器
    session_manager session_manager_;                     ///< 会话管理器
    sni_manager sni_;                                     ///< SNI证书管理器

    http_cookie_name cookie_name_{http_cookie_name::JSESSIONID()}; ///< 会话Cookie名称
    unique_ptr<http::session_store> session_store_;                ///< 可插拔会话存储后端

    mutable mutex conn_mutex_;
    unordered_map<string, size_t> conn_per_ip_; ///< 每个IP的连接计数

    static http_request parse_request(tcp_socket* client_socket, session_manager& manager, http::session_store* store,
                                      const http_cookie_name& name, byte_size max_header_size, byte_size max_body_size,
                                      size_t max_header_count, milliseconds body_read_timeout, string& pending);

public:
    byte_size max_server_header_size{16_KB}; ///< 最大请求头大小
    byte_size max_server_body_size{100_MB};  ///< 最大请求体大小
    bool enable_websocket{true};             ///< 是否启用WebSocket
    bool enable_connect{false};              ///< 是否启用CONNECT隧道（仍需 connect_allowlist）
    vector<string> connect_allowlist;        ///< CONNECT 目标白名单

    size_t max_connections_per_ip{0};        ///< 每IP最大连接数（0=不限制）
    size_t max_header_count{100};            ///< 最大请求头数量
    size_t max_keep_alive_requests{1000};    ///< 单连接最大keep-alive请求数（0=不限制）
    size_t max_h2c_upgrades{32};             ///< 最大h2c升级连接数
    uint32_t h2_max_concurrent_streams{100}; ///< HTTP/2 单连接最大并发流数
    milliseconds body_read_timeout{30000};   ///< 请求体读取超时（毫秒）
    bool trust_proxy_headers{false};         ///< 是否信任 X-Forwarded-For / X-Real-IP

    /**
     * @brief 是否启用事件驱动 HTTP/1 连接循环
     * @note 仅对明文 TCP 连接生效
     * @note `max_connections_per_ip > 0` 时回退同步循环
     * @note 启用后 HTTP/1 CONNECT 与协议升级 WebSocket/h2c 不可用
     */
    bool enable_async_http1{false};

    // TODO: HTTP/3 (QUIC) protocol support — integrate QUIC transport (RFC 9114) for 0-RTT, reduced head-of-line blocking
    // TODO: Configuration file support — load server settings from YAML/JSON config files (port, SSL, worker_count, limits)
    // TODO: Server-sent events (SSE) — add SSE stream support for unidirectional real-time data push to browsers
    // TODO: Actuator-style management endpoints — /actuator/metrics, /actuator/env, /actuator/loggers, /actuator/threaddump
    // TODO: Hot reload / DevTools — watch static file directory for changes and notify connected browsers (LiveReload)

private:
    unordered_map<string, function<bool(http_request&, tcp_socket*)>> upgrade_handlers_;

    struct async_forward_state;
    struct async_http1_session;

    void handle_client(unique_ptr<tcp_socket> client_socket);
    void handle_client_async(unique_ptr<tcp_socket> client_socket);
    void handle_request_with_forward_async(http_request request, function<void(http_request&, http_response)> cb);
    bool try_upgrade(unique_ptr<tcp_socket>& client_socket, http_request& request);
    void handle_connect(const unique_ptr<tcp_socket>& client_socket, http_request& request);
    http_response handle_request_with_forward(http_request& request);
    void persist_session(http_request& request) noexcept;

public:
    /**
     * @brief 构造HTTP服务器
     * @param port 监听端口
     * @param ioc 异步 I/O 执行上下文
     * @param worker_count 工作线程数（0=CPU线程数）
     */
    explicit http_server(ports port, reactor& ioc, size_t worker_count = 0);

    /**
     * @brief 构造HTTPS服务器
     * @param port 监听端口
     * @param ioc 异步 I/O 执行上下文
     * @param ctx SSL上下文（必须已加载证书）
     * @param worker_count 工作线程数（0=CPU线程数）
     */
    http_server(ports port, reactor& ioc, ssl_context ctx, size_t worker_count = 0);

    ~http_server();

    http_server(const http_server&) = delete;
    http_server& operator=(const http_server&) = delete;

    http_server(http_server&&) noexcept = delete;
    http_server& operator=(http_server&&) noexcept = delete;

    /**
     * @brief 加载SSL证书
     * @param cert_file 证书文件路径
     * @param key_file 私钥文件路径
     * @return 加载成功返回true
     */
    bool load_certificate(const path& cert_file, const path& key_file);

    /**
     * @brief 添加SNI多域名证书
     * @param hostname 域名（如 "example.com"）
     * @param ctx 该域名的SSL上下文
     *
     * 允许同一端口为不同域名提供不同证书。
     * 在TLS握手时根据客户端SNI自动选择对应证书。
     */
    void add_sni_host(const string& hostname, ssl_context ctx) { sni_.add_host(hostname, move(ctx)); }

    /**
     * @brief 获取SNI管理器
     * @return SNI管理器引用
     */
    NEFORCE_NODISCARD sni_manager& sni() noexcept { return sni_; }

    /**
     * @brief 获取SNI管理器常量引用
     * @return SNI管理器常量引用
     */
    NEFORCE_NODISCARD const sni_manager& sni() const noexcept { return sni_; }

    /**
     * @brief 获取路由器引用
     * @return 路由器引用
     */
    NEFORCE_NODISCARD http_router& router() noexcept { return router_; }

    /**
     * @brief 获取路由器常量引用
     * @return 路由器常量引用
     */
    NEFORCE_NODISCARD const http_router& router() const noexcept { return router_; }

    /**
     * @brief 获取WebSocket服务器引用
     * @return WebSocket服务器引用
     */
    NEFORCE_NODISCARD websocket_server& websocket() noexcept { return ws_server_; }

    /**
     * @brief 获取WebSocket服务器常量引用
     * @return WebSocket服务器常量引用
     */
    NEFORCE_NODISCARD const websocket_server& websocket() const noexcept { return ws_server_; }

    /**
     * @brief 设置会话Cookie名称
     * @param name Cookie名称
     */
    void set_cookie_name(http_cookie_name name) noexcept { cookie_name_ = move(name); }

    /**
     * @brief 设置自定义会话存储后端
     * @param store 会话存储实现
     *
     * 可传入 redis_session_store 等实现以实现分布式会话。
     * 不设置则使用默认内存存储（session_manager内置）。
     */
    void set_session_store(unique_ptr<session_store> store) noexcept { session_store_ = move(store); }

    /**
     * @brief 获取会话存储后端
     * @return 存储后端指针，未设置返回nullptr
     */
    NEFORCE_NODISCARD http::session_store* session_store() noexcept { return session_store_.get(); }

    /**
     * @brief 获取会话Cookie名称
     * @return Cookie名称
     */
    NEFORCE_NODISCARD const http_cookie_name& cookie_name() const noexcept { return cookie_name_; }

    /**
     * @brief 设置会话清理间隔
     * @param interval 间隔时间
     */
    void set_session_cleanup_interval(seconds interval) noexcept { session_manager_.set_cleanup_interval(interval); }

    /**
     * @brief 设置最大会话数
     * @param max 最大数量
     */
    void set_max_sessions(size_t max) noexcept { session_manager_.set_max_sessions(max); }

    /**
     * @brief 注册协议升级处理器
     * @param protocol 协议名（如 "websocket", "h2c"）
     * @param handler 处理器函数，接收请求和socket，返回true表示已处理
     *
     * 服务器收到 Upgrade 请求时，按 Upgrade 头部值查找并调用对应处理器。
     * WebSocket 升级处理器已默认注册（当 enable_websocket 为 true 时）。
     */
    void set_upgrade_handler(string protocol, function<bool(http_request&, tcp_socket*)> handler) {
        upgrade_handlers_[move(protocol)] = move(handler);
    }

    /**
     * @brief 获取监听端口
     * @return 端口号
     */
    NEFORCE_NODISCARD ports port() const noexcept { return server_->port(); }

    /**
     * @brief 检查服务器是否运行中
     * @return 运行中返回true
     */
    NEFORCE_NODISCARD bool is_running() const noexcept { return server_->is_running(); }

    /**
     * @brief 获取会话（从请求中）
     * @param request HTTP请求
     * @param create 不存在时是否创建
     * @return 会话指针
     */
    NEFORCE_NODISCARD http_session* get_session(http_request& request, bool create = false);

    /**
     * @brief 再生当前请求的会话 ID
     * @param request HTTP 请求
     * @return 新会话 ID，无可物化会话时返回空字符串
     */
    string regenerate_session(http_request& request);

    /**
     * @brief 启动服务器
     * @param backlog 连接队列大小
     * @return 启动成功返回true
     */
    bool start(int backlog = socket_base::max_backlog) { return server_->start(backlog); }

    /**
     * @brief 停止服务器
     */
    void stop() noexcept { server_->stop(); }

    /**
     * @brief 获取底层服务器指针
     * @return 服务器指针
     */
    NEFORCE_NODISCARD tcp_server_base* server() noexcept { return server_.get(); }

    /**
     * @brief 获取底层服务器常量指针
     * @return 服务器常量指针
     */
    NEFORCE_NODISCARD const tcp_server_base* server() const noexcept { return server_.get(); }
};

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_SERVER_HPP__
