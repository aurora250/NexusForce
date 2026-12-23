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
#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/crypto/x509_store.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/core/sync/shared_mutex.hpp"
#include "NeForce/network/http/websocket/websocket.hpp"
#include "NeForce/network/http/http_constants.hpp"
#include "NeForce/network/http/http_metrics.hpp"
#include "NeForce/network/http/http_router.hpp"
#include "NeForce/network/http/session_store.hpp"
#include "NeForce/network/ssl/sni_manager.hpp"
#include "NeForce/network/tcp/tcp_server.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

class http2_connection;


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
    friend class http2_connection;
    friend class http3_server;

public:
    using socket_type = tcp_socket; ///< Socket类型

    /**
     * @brief 请求体读取前的预处理回调类型
     * @param request 请求
     * @param response 相应
     *
     * 回调在请求行和头部解析完成后、`Expect: 100-continue` 与请求体读取前调用。
     * 返回 false 时使用 response 作为响应并关闭连接。
     */
    using pre_body_handler = function<bool(http_request& request, http_response& response)>;

    /**
     * @struct http3_server_config
     * @brief HTTP/3 QUIC over UDP 监听配置
     */
    struct NEFORCE_API http3_server_config {
        string certificate_pem;                          ///< 服务端证书链 PEM
        string private_key_pem;                          ///< 服务端私钥 PEM
        milliseconds accept_timeout{1000};               ///< 初包等待及握手各自的超时，范围 1 到 10000 毫秒
        shared_ptr<const x509_store> client_trust_store; ///< 客户端证书认证信任库
        size_t max_connections = 64;                     ///< 并发 HTTP/3 会话上限
        size_t response_workers = 2;                     ///< 每个会话的响应工作线程数
        size_t max_pending_requests = 32;                ///< 每个会话排队与执行中的请求数上限
        byte_size max_pending_bytes{16_MB};              ///< 每个会话已接纳的正文与字段字节预算
        milliseconds drain_timeout{5000};                ///< 停止时等待已接纳响应的时间
        ports port;                                      ///< UDP 监听端口，0 表示由系统分配
        bool verify_client = false;                      ///< 是否要求并校验客户端证书
        bool allow_tcp_with_client_auth = false;         ///< 要求客户端证书时是否仍允许 TCP 监听
    };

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
        seconds max_lifetime_{0};                     ///< 新建会话的默认绝对生命周期

        session_manager();
        ~session_manager();

        session_manager(const session_manager&) = delete;
        session_manager& operator=(const session_manager&) = delete;

        session_manager(session_manager&&) noexcept = delete;
        session_manager& operator=(session_manager&&) noexcept = delete;

        session_ptr acquire_session(const string& session_id, bool create = true);
        http_session* get_session(const string& session_id, bool create = true);
        string regenerate_session(http_session& session);
        void remove_session(const string& session_id);
        void cleanup_expired_sessions();
        bool session_exists(const string& session_id) const noexcept;

        size_t session_count() const noexcept;
        void set_cleanup_interval(seconds interval) noexcept;
        void set_max_sessions(size_t max) noexcept;

        /**
         * @brief 设置新建会话的默认绝对生命周期
         * @param lifetime 生命周期，0 表示不限制
         */
        void set_default_max_lifetime(seconds lifetime) noexcept;

        /**
         * @brief 设置会话事件回调
         * @param handler 回调，为空表示关闭事件通知
         */
        void set_event_handler(session_event_handler handler);

        /**
         * @brief 获取当前会话事件回调的副本
         * @return 回调副本
         */
        NEFORCE_NODISCARD session_event_handler event_handler() const;

        /**
         * @brief 立即清理一次过期会话
         */
        void cleanup_expired_sessions_now();

    private:
        session_event_handler event_handler_; ///< 会话事件回调
        mutable mutex event_mutex_;           ///< 保护事件回调

        void emit_event(session_event_type type, const string& session_id, const string& reason = {}) const;
    };

private:
    struct async_session_entry {
        weak_ptr<int> token;     ///< 会话存活令牌
        function<void()> closer; ///< 关闭动作
    };

    reactor* ctx_{nullptr};                               ///< 异步 I/O 执行上下文
    unique_ptr<tcp_server_base> server_;                  ///< TCP/SSL服务器
    vector<shared_ptr<http2_connection>> h2_connections_; ///< 活跃的HTTP/2连接
    mutable mutex h2c_mutex_;                             ///< 保护h2c列表
    condition_variable h2_drained_;                       ///< 通知 HTTP/2 连接完成排空
    http_router router_;                                  ///< HTTP路由器
    websocket_server ws_server_;                          ///< WebSocket服务器
    session_manager session_manager_;                     ///< 会话管理器
    sni_manager sni_;                                     ///< SNI证书管理器

    http_cookie_name cookie_name_{http_cookie_name::JSESSIONID()}; ///< 会话Cookie名称
    unique_ptr<http::session_store> session_store_;                ///< 可插拔会话存储后端
    session_event_handler session_event_handler_;                  ///< 会话事件回调
    pre_body_handler pre_body_handler_;                            ///< 请求体读取前的预处理回调

    struct http3_listener;
    unique_ptr<http3_listener> http3_listener_; ///< HTTP/3 UDP 监听器
    mutable mutex http3_mutex_;                 ///< 保护 H3 监听器
    mutex lifecycle_mutex_;                     ///< 串行化服务器启停和 HTTP/3 配置
    atomic<size_t> active_connections_{0};      ///< 当前活跃连接数
    string metrics_path_{"/metrics"};           ///< Prometheus 端点路径
    atomic<bool> http3_tcp_isolated_{false};
    atomic<bool> stopping_{false}; ///< 服务器正在停止

    shared_ptr<atomic<bool>> lifetime_{make_shared<atomic<bool>>(true)}; ///< 异步会话生命周期令牌
    atomic<bool> deferred_stop_running_{false};                          ///< 是否已有延迟停机线程在执行

    mutable mutex async_sessions_mutex_;         ///< 保护异步 HTTP/1 会话关闭动作
    vector<async_session_entry> async_sessions_; ///< 活跃异步 HTTP/1 会话关闭动作
    bool h2_stopping_{false};                    ///< 停止期间拒绝新的 HTTP/2 连接
    bool metrics_endpoint_enabled_{false};       ///< 是否注册了 Prometheus 端点

    bool start_http3_listener();
    void stop_http3_listener() noexcept;

    mutable mutex conn_mutex_;
    unordered_map<string, size_t> conn_per_ip_; ///< 每个IP的连接计数

    mutable mutex active_socket_mutex_;         ///< 保护活跃客户端 socket 表
    vector<native_socket_type> active_sockets_; ///< 处于 HTTP/1 阻塞循环的连接句柄
    vector<native_socket_type> idle_sockets_;   ///< 当前阻塞等待下一个请求的连接句柄
    unordered_map<string, function<bool(http_request&, tcp_socket*)>> upgrade_handlers_;

    struct connection_accounting;
    vector<shared_ptr<connection_accounting>> ws_accounting_;     ///< 延迟回收的 WebSocket 连接计数
    vector<shared_ptr<connection_accounting>> custom_accounting_; ///< 自定义升级处理器的连接计数
    mutex ws_accounting_mutex_;                                   ///< 保护延迟回收列表

    NEFORCE_NODISCARD bool config_frozen() const noexcept;
    void release_connection_accounting(const string& client_ip, bool count_ip, shared_ptr<atomic<bool>> life) noexcept;
    void reconcile_ws_accounting() noexcept;

    void register_active_socket(native_socket_type handle);
    void unregister_active_socket(native_socket_type handle) noexcept;
    void shutdown_active_sockets() noexcept;
    void shutdown_idle_sockets() noexcept;
    void mark_socket_idle(native_socket_type handle);
    void mark_socket_busy(native_socket_type handle) noexcept;
    void drain_http2_connections();
    void perform_stop() noexcept;
    void track_async_session(weak_ptr<int> token, function<void()> closer);
    void close_async_sessions() noexcept;

    void prepare_dispatch(http_request& request);
    void finish_dispatch(http_request& request, http_response& response);
    void report_parse_error(http_status status, string_view detail, const http_request* request) noexcept;
    static http_request parse_request(tcp_socket* client_socket, byte_size max_header_size, byte_size max_body_size,
                                      size_t max_header_count, milliseconds body_read_timeout,
                                      milliseconds request_read_timeout, string& pending,
                                      const pre_body_handler& pre_body_handler, const atomic<bool>* stopping = nullptr);

public:
    /**
     * @brief 访问日志回调类型
     * @param request 请求
     * @param response 响应
     * @param elapsed 处理耗时
     */
    using access_log_callback = function<void(const http_request&, const http_response&, milliseconds)>;

    /**
     * @brief 错误日志回调类型
     * @param request 请求，解析阶段失败时为 nullptr
     * @param status 错误状态码
     * @param detail 错误描述
     */
    using error_log_callback = function<void(const http_request*, http_status, const string&)>;

    byte_size max_server_header_size{16_KB}; ///< 最大请求头大小
    byte_size max_server_body_size{100_MB};  ///< 最大请求体大小
    vector<string> connect_allowlist;        ///< CONNECT 目标白名单

    size_t max_connections_per_ip{0};           ///< 每 IP 最大连接数，0 表示不限制
    size_t max_header_count{100};               ///< 最大请求头数量
    size_t max_keep_alive_requests{1000};       ///< 单连接最大 keep-alive 请求数，0 表示不限制
    size_t max_h2c_upgrades{32};                ///< 最大 h2c 升级连接数
    milliseconds h2_drain_timeout{5000};        ///< 停止时等待正在处理的 HTTP/2 流的上限
    milliseconds body_read_timeout{30000};      ///< 请求体读取超时
    milliseconds request_read_timeout{30000};   ///< 单个请求总读取上限，0 表示不限制
    milliseconds response_write_timeout{30000}; ///< 单次响应写超时，0 表示不限制
    milliseconds shutdown_grace_timeout{5000};  ///< stop() 等待在途 HTTP/1 请求完成的上限
    size_t max_connections{1024};               ///< 最大并发 HTTP/1 连接处理数，0 表示不限制
    size_t max_h2_connections{256};             ///< 最大并发 HTTP/2 连接数，0 表示不限制
    size_t max_websocket_sessions{1024};        ///< 最大并发 WebSocket 会话数，0 表示不限制
    byte_size h2_max_request_body_size{1_MB};   ///< 单个 HTTP/2 流的最大请求体，0 表示沿用连接默认值
    uint32_t h2_max_concurrent_streams{100};    ///< HTTP/2 单连接最大并发流数
    bool enable_websocket{true};                ///< 是否启用 WebSocket
    bool enable_connect{false};                 ///< 是否启用 CONNECT 隧道
    bool trust_proxy_headers{false};            ///< 是否信任 X-Forwarded-For / X-Real-IP
    bool session_store_fail_open{false};        ///< 会话存储后端出错时是否降级为新建匿名会话
    seconds session_max_lifetime{0};            ///< 新建会话的绝对生命周期，0 表示不限制
    seconds session_rotation_interval{0};       ///< 会话 ID 周期轮换间隔，0 表示不轮换
    string metrics_auth_token;                  ///< 非空时访问指标端点需携带 `Authorization: Bearer <token>`

    access_log_callback access_log; ///< 完成的请求写入访问日志
    error_log_callback error_log;   ///< 解析期错误/后端故障写入错误日志

    /**
     * @brief 是否启用事件驱动 HTTP/1 连接循环
     * @note 仅对明文 TCP 连接生效
     * @note `max_connections_per_ip > 0` 时回退同步循环
     * @note 启用后 HTTP/1 CONNECT 与协议升级 WebSocket/h2c 不可用
     */
    bool enable_async_http1{false};

private:
    struct async_forward_state;
    struct async_http1_session;

    void handle_client(unique_ptr<tcp_socket> client_socket);
    void handle_client_async(unique_ptr<tcp_socket> client_socket, shared_ptr<connection_accounting> accounting);
    void handle_request_with_forward_async(http_request request, function<void(http_request&, http_response)> cb);
    bool try_upgrade(unique_ptr<tcp_socket>& client_socket, http_request& request,
                     const shared_ptr<connection_accounting>& accounting);
    bool try_h2c_upgrade(unique_ptr<tcp_socket>& client_socket, http_request& request,
                         const shared_ptr<connection_accounting>& accounting);
    void start_http2_connection(const shared_ptr<http2_connection>& conn, http_request* upgrade_request = nullptr,
                                const shared_ptr<connection_accounting>& accounting = nullptr);
    void handle_connect(const unique_ptr<tcp_socket>& client_socket, http_request& request);
    http_response handle_request_with_forward(http_request& request);
    void persist_session(http_request& request) noexcept;

public:
    /**
     * @brief 构造 HTTP 服务器
     * @param port 监听端口
     * @param ioc 异步 I/O 执行上下文
     * @param worker_count 工作线程数，0 表示 CPU 线程数
     */
    explicit http_server(ports port, reactor& ioc, size_t worker_count = 0);

    /**
     * @brief 构造 HTTPS 服务器
     * @param port 监听端口
     * @param ioc 异步 I/O 执行上下文
     * @param ctx 已加载证书的 SSL 上下文
     * @param worker_count 工作线程数，0 表示 CPU 线程数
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
    void add_sni_host(const string& hostname, ssl_context ctx);

    /**
     * @brief 获取SNI管理器
     * @return SNI管理器引用
     */
    NEFORCE_NODISCARD sni_manager& sni() noexcept;

    /**
     * @brief 获取SNI管理器常量引用
     * @return SNI管理器常量引用
     */
    NEFORCE_NODISCARD const sni_manager& sni() const noexcept;

    /**
     * @brief 获取路由器引用
     * @return 路由器引用
     */
    NEFORCE_NODISCARD http_router& router() noexcept;

    /**
     * @brief 获取路由器常量引用
     * @return 路由器常量引用
     */
    NEFORCE_NODISCARD const http_router& router() const noexcept;

    /**
     * @brief 获取WebSocket服务器引用
     * @return WebSocket服务器引用
     */
    NEFORCE_NODISCARD websocket_server& websocket() noexcept;

    /**
     * @brief 获取WebSocket服务器常量引用
     * @return WebSocket服务器常量引用
     */
    NEFORCE_NODISCARD const websocket_server& websocket() const noexcept;

    /**
     * @brief 设置会话Cookie名称
     * @param name Cookie名称
     */
    void set_cookie_name(http_cookie_name name) noexcept;

    /**
     * @brief 设置自定义会话存储后端
     * @param store 会话存储实现
     *
     * 不设置则使用默认内存存储。
     *
     * @note 服务器运行中调用将被忽略
     */
    void set_session_store(unique_ptr<http::session_store> store) noexcept;

    /**
     * @brief 获取会话存储后端
     * @return 存储后端指针，未设置返回nullptr
     */
    NEFORCE_NODISCARD http::session_store* session_store() noexcept;

    /**
     * @brief 设置会话生命周期事件回调
     * @param handler 回调，为空表示关闭事件通知
     */
    void set_session_event_handler(session_event_handler handler);

    /**
     * @brief 获取会话Cookie名称
     * @return Cookie名称
     */
    NEFORCE_NODISCARD const http_cookie_name& cookie_name() const noexcept;

    /**
     * @brief 设置会话清理间隔
     * @param interval 间隔时间
     */
    void set_session_cleanup_interval(seconds interval) noexcept;

    /**
     * @brief 设置最大会话数
     * @param max 最大数量
     */
    void set_max_sessions(size_t max) noexcept;

    /**
     * @brief 注册协议升级处理器
     * @param protocol 协议名（如 "websocket", "h2c"）
     * @param handler 处理器函数，接收请求和socket，返回true表示已处理
     *
     * 服务器收到 Upgrade 请求时，按 Upgrade 头部值查找并调用对应处理器。
     * WebSocket 升级处理器已默认注册（当 enable_websocket 为 true 时）。
     *
     * @note 服务器运行中调用将被忽略
     */
    void set_upgrade_handler(string protocol, function<bool(http_request&, tcp_socket*)> handler);

    /**
     * @brief 设置请求体读取前的预处理回调
     * @param handler 回调，为空表示关闭该钩子
     * @note 设置该回调时，异步 HTTP/1 事件路径会回退到同步处理以保证钩子时机
     * @note 服务器运行中调用将被忽略
     */
    void set_pre_body_handler(pre_body_handler handler);

    /**
     * @brief 获取监听端口
     * @return 端口号
     */
    NEFORCE_NODISCARD ports port() const noexcept;

    /**
     * @brief 检查服务器是否运行中
     * @return 运行中返回true
     */
    NEFORCE_NODISCARD bool is_running() const noexcept;

    /**
     * @brief 从请求中获取会话
     * @param request HTTP 请求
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
     * @brief 启用 HTTP/3 over QUIC 监听
     * @param config 证书、私钥与 UDP 端口
     * @return 凭据校验及配置成功返回 true，端口不可用或 TCP 已运行而请求隔离时返回 false
     * @throws value_exception 缺少必需凭据或信任库、监听限制不合法，或从 HTTP/3 请求回调调用
     * @note 需要服务端证书链与私钥 PEM；UDP 端口不能与已占用的 H3 端口冲突
     * @note 要求客户端证书时默认禁用 TCP。已有 TCP 监听时须先 stop() 再启用隔离
     * @warning 仅在另有 TCP 认证或隔离措施时使用 allow_tcp_with_client_auth
     */
    bool enable_http3(http3_server_config config);

    /**
     * @brief 关闭 HTTP/3 监听
     * @return 原本处于启用状态返回 true，从 HTTP/3 请求回调调用时返回 false
     */
    bool disable_http3() noexcept;

    /**
     * @brief 检查 HTTP/3 监听是否运行中
     * @return 运行中返回 true
     */
    NEFORCE_NODISCARD bool http3_running() const noexcept;

    /**
     * @brief 获取 HTTP/3 UDP 端口
     * @return 端口，未启用返回 none
     */
    NEFORCE_NODISCARD ports http3_port() const noexcept;

    /**
     * @brief 注册 Prometheus 指标端点
     * @param path 路径
     * @return 注册成功返回 true
     */
    bool enable_metrics_endpoint(string path = "/metrics");

    /**
     * @brief 检查指标端点是否已注册
     * @return 已注册返回 true
     */
    NEFORCE_NODISCARD bool metrics_endpoint_enabled() const noexcept;

    /**
     * @brief 获取当前登记的活跃 HTTP/1 socket 数
     * @return 活跃 socket 数
     */
    NEFORCE_NODISCARD size_t active_socket_count() const noexcept;

    /**
     * @brief 获取当前活跃连接数
     * @return 活跃连接数
     */
    NEFORCE_NODISCARD size_t active_connections() const noexcept;

    /**
     * @brief 启动服务器
     * @param backlog 连接队列大小
     * @return 启动成功返回 true，从 HTTP/3 请求回调调用时返回 false
     */
    bool start(int backlog = socket_base::max_backlog);

    /**
     * @brief 停止服务器
     */
    void stop() noexcept;

    /**
     * @brief 获取底层服务器指针
     * @return 服务器指针
     */
    NEFORCE_NODISCARD tcp_server_base* server() noexcept;

    /**
     * @brief 获取底层服务器常量指针
     * @return 服务器常量指针
     */
    NEFORCE_NODISCARD const tcp_server_base* server() const noexcept;
};

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_SERVER_HPP__
