#ifndef NEFORCE_NETWORK_HTTP_HTTP_CLIENT_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_CLIENT_HPP__

/**
 * @file http_client.hpp
 * @brief HTTP客户端实现
 *
 * 此文件提供了完整的HTTP客户端实现，支持HTTP/HTTPS请求、重定向、
 * Cookie管理、代理、文件下载等功能。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/crypto/x509_store.hpp"
#include "NeForce/core/file/path.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/network/http/http_client_message.hpp"
#include "NeForce/network/tcp/tcp_client.hpp"
#include "NeForce/network/util/url.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

class http2_client;


/**
 * @class http_stream_handle
 * @brief 流式请求控制句柄
 */
class NEFORCE_API http_stream_handle {
public:
    http_stream_handle() = default;
    ~http_stream_handle() = default;

    http_stream_handle(const http_stream_handle&) = delete;
    http_stream_handle& operator=(const http_stream_handle&) = delete;

    /**
     * @brief 取消进行中的流式请求
     * @note HTTP/1.1 会断开连接，HTTP/2 会取消当前流，健康的连接仍可复用
     */
    void abort() noexcept;

    /**
     * @brief 查询是否已请求取消
     * @return 已置位取消标记返回true
     */
    NEFORCE_NODISCARD bool is_aborted() const noexcept { return aborted_.load(); }

    /**
     * @brief 清除取消标记，供复用句柄发起下一次请求
     */
    void reset() noexcept {
        aborted_.store(false);
        handle_.store(invalid_socket);
    }

private:
    friend class http_client;

    void attach(const native_socket_type handle) noexcept { handle_.store(handle); }
    void detach() noexcept { handle_.store(invalid_socket); }

    atomic<bool> aborted_{false};                       ///< 是否已请求取消
    atomic<native_socket_type> handle_{invalid_socket}; ///< 当前绑定的 socket 句柄
};

/**
 * @struct http_stream_observer
 * @brief 流式响应观察者
 * @warning 回调不得重入或关闭发起请求的客户端，可通过句柄取消当前流
 */
struct http_stream_observer {
    function<void(const http_client_response&)> on_headers; ///< 响应头到达回调
    function<bool(string_view data)> on_data;               ///< 正文片段回调，返回 false 立即中止
};


/**
 * @class http_client
 * @brief HTTP客户端类
 *
 * 提供完整的HTTP客户端功能，支持同步和异步请求。
 *
 * 主要功能：
 * - HTTP/HTTPS请求
 * - 自动重定向处理
 * - Cookie持久化
 * - 请求/响应超时控制
 * - 代理支持
 * - 文件下载
 * - 异步请求
 * - SSL/TLS支持
 * - 进度回调
 * - 分块传输处理
 *
 * 使用示例：
 * @code
 * // 创建HTTP客户端
 * http_client client;
 *
 * // GET请求
 * auto response = client.get("https://api.example.com/users");
 * if (response.is_success()) {
 *     println(response.body);
 * }
 *
 * // POST JSON请求
 * string json = R"({"name": "John", "age": 30})";
 * auto post_resp = client.post_json("https://api.example.com/users", json);
 *
 * // POST表单请求
 * flat_unordered_map<string, string> form = {{"username", "john"}, {"password", "123"}};
 * auto form_resp = client.post_form("https://example.com/login", form);
 *
 * // 设置自定义请求头
 * flat_unordered_map<string, string> headers = {{"Authorization", "Bearer token123"}};
 * auto auth_resp = client.get("https://api.example.com/profile", headers);
 *
 * // 下载文件
 * client.download_file("https://example.com/file.zip", "/path/to/save/file.zip");
 *
 * // 设置代理
 * client.set_proxy("proxy.example.com", 8080);
 *
 * // 设置超时
 * client.set_timeout(milliseconds(5000));
 *
 * // 异步请求
 * auto future = client.request_async(req);
 * auto async_resp = future.get();
 * @endcode
 */
class NEFORCE_API http_client {
public:
    /**
     * @enum protocol_preference
     * @brief 协议选择偏好
     */
    enum class protocol_preference : uint8_t {
        http1_1 = 0,    ///< 使用 HTTP/1.1
        http2 = 1,      ///< 优先 HTTP/2
        http3 = 2,      ///< 使用 HTTP/3 over QUIC
        auto_select = 3 ///< 优先 HTTP/3，失败回退 HTTP/1.1
    };

    /**
     * @struct retry_policy
     * @brief 重试策略
     * @note 仅在请求确定未处理或请求幂等时重试，不重放流式上传或已交付给观察者的响应
     */
    struct retry_policy {
        uint16_t max_attempts = 1;            ///< 总尝试次数，1 表示不重试
        milliseconds initial_backoff{200};    ///< 首次退避时长
        milliseconds max_backoff{5000};       ///< 单次退避时长上限
        uint16_t backoff_multiplier = 2;      ///< 退避倍数，每次失败后乘该值
        bool honor_retry_after = true;        ///< 是否优先采用响应的 `Retry-After` 头作为退避时长
        bool retry_on_transport_error = true; ///< 传输层失败时是否重试
        bool retry_on_status_code = true;     ///< 可重试状态码是否重试
        milliseconds total_timeout{0};        ///< 整条逻辑请求的总时长上限，0 表示不限
    };

    /**
     * @struct config
     * @brief HTTP客户端配置
     */
    struct config {
        milliseconds connect_timeout{5000};                 ///< 连接超时
        milliseconds send_timeout{5000};                    ///< 发送超时
        milliseconds receive_timeout{5000};                 ///< 接收超时
        uint16_t max_redirects = 5;                         ///< 最大重定向次数
        bool follow_redirects = true;                       ///< 是否跟随重定向
        bool keep_alive = true;                             ///< 是否复用连接
        milliseconds keep_alive_idle_timeout{60000};        ///< 空闲连接复用上限，超过后重连；0 表示不限制
        milliseconds stream_idle_timeout{300000};           ///< 流式响应两段正文之间的最长空闲，0 表示沿用接收超时
        bool verify_ssl = true;                             ///< 是否验证SSL证书
        byte_size max_response_size{10_MB};                 ///< 最大响应大小
        byte_size buffer_size{8_KB};                        ///< 缓冲区大小
        flat_unordered_map<string, string> default_headers; ///< 默认请求头
        string user_agent{"NexusForce HTTP Client/1.0"};    ///< User-Agent
        string proxy_host;                                  ///< 代理主机
        ports proxy_port{ports::undef};                     ///< 代理端口
        string proxy_username;                              ///< 代理认证用户名
        string proxy_password;                              ///< 代理认证密码
        retry_policy retry;                                 ///< 重试策略
        protocol_preference preferred{protocol_preference::http1_1}; ///< 协议偏好
        bool fallback_to_http1{true};                                ///< 首选协议连接失败时是否回退 HTTP/1.1
        bool enable_tracing{true};                                   ///< 是否自动传播 W3C traceparent
        string http3_certificate_pem;                   ///< HTTP/3 客户端证书链，配置后不自动跟随跨源重定向
        string http3_private_key_pem;                   ///< HTTP/3 客户端私钥
        shared_ptr<const x509_store> http3_trust_store; ///< HTTP/3 服务端证书信任库，为空时使用系统根
    };

    using progress_callback_t = function<void(size_t, size_t)>; ///< 进度回调类型
    using error_callback_t = function<void(const exception&)>;  ///< 错误回调类型
    using time_point = steady_clock::time_point;                ///< 时间点类型
    using client_type = ssl_client;                             ///< 底层客户端类型

private:
    struct raw_response {
        string data;            ///< 完整响应头 + 正文原始字节
        bool keep_alive{false}; ///< 后端连接是否仍可复用
    };

    struct request_budget {
        uint16_t retries_left{0};
        uint16_t retry_index{0};
        bool has_deadline{false};
        time_point deadline;
    };

    enum class attempt_failure : uint8_t {
        none,
        unprocessed,
        uncertain,
        terminal
    };

    client_type client_;                                    ///< TCP/SSL客户端
    reactor* ctx_{nullptr};                                 ///< 异步 I/O 执行上下文
    config config_;                                         ///< 客户端配置
    flat_unordered_map<string, http_cookie> cookie_jar_;    ///< Cookie存储
    mutable mutex cookie_mutex_;                            ///< 保护并发 HTTP/3 请求的 Cookie 存储
    flat_unordered_map<string, string> persistent_headers_; ///< 持久化请求头
    mutable mutex mutex_;                                   ///< 保护共享数据
    mutable mutex request_mutex_;                           ///< 单请求在途保护

    progress_callback_t progress_callback_; ///< 进度回调
    error_callback_t error_callback_;       ///< 错误回调
    time_point last_activity_;              ///< 上一次响应结束时刻

    string proxy_tunnel_host_;              ///< 当前 CONNECT 隧道目标主机
    ports proxy_tunnel_port_{ports::undef}; ///< 当前 CONNECT 隧道目标端口
    bool proxy_tunnel_active_{false};       ///< 当前连接是否为已建立 TLS 的代理隧道

    struct http3_connection;
    shared_ptr<http3_connection> h3_connection_; ///< 复用的 HTTP/3 连接
    mutable mutex h3_mutex_;                     ///< 保护 HTTP/3 连接缓存
    unique_ptr<http2_client> h2_client_;         ///< 复用的 HTTP/2 客户端
    optional<ssl_context> custom_ssl_context_;   ///< 源站 TLS 配置，不用于连接明文代理

    request_budget stream_budget_;

private:
    string build_request_str(const http_client_request& req, const url& req_url) const;
    NEFORCE_NODISCARD string build_fast_request(const http_client_request& req) const;
    NEFORCE_NODISCARD raw_response read_raw_response(bool head);
    bool prepare_connection(const string& scheme, const string& host, ports port);
    bool establish_proxy_tunnel(const string& host, ports port);
    NEFORCE_NODISCARD string proxy_authorization() const;
    bool send_request(string_view request_str, time_point& send_start);

    optional<http_client_response> read_response(time_point& receive_start, const string& request_host,
                                                 const string& request_path, bool expect_body,
                                                 http_client_error& error);

    void update_cookies(const vector<http_cookie>& resp_cookies, const url& request_url);
    string build_cookie_header(const url& request_url) const;
    bool allow_cross_origin_redirect() const noexcept;

    bool prepare_connection(const http_client_request& request) {
        return prepare_connection(request.scheme, request.host, request.port);
    }

    bool should_retry(const http_client_request& request, const http_client_response& response,
                      attempt_failure failure) const noexcept;

    NEFORCE_NODISCARD request_budget make_request_budget() const noexcept;
    http_client_response do_request_once(http_client_request request, int redirect_count, attempt_failure& failure,
                                         request_budget& budget);
    http_client_response do_request(http_client_request request, int redirect_count = 0);
    http_client_response do_request(http_client_request request, int redirect_count, request_budget& budget);
    NEFORCE_NODISCARD optional<http_client_response>
    try_http3_request(const http_client_request& request, const url& request_url, attempt_failure& failure);
    void close_http3_connection() noexcept;
    bool connect_http2(const http_client_request& request);
    optional<http_client_response> try_http2_request(const http_client_request& request, attempt_failure& failure);
    http_client_response stream_http2(const http_client_request& request, const http_stream_observer& observer,
                                      http_stream_handle* handle, int redirect_count, attempt_failure& failure);
    optional<http_client_response> stream_http3(const http_client_request& request, const url& origin,
                                                const http_stream_observer& observer, http_stream_handle* handle,
                                                int redirect_count, attempt_failure& failure);
    shared_ptr<http3_connection> connect_http3(const http_client_request& request);
    http_client_request prepare_multiplexed_request(const http_client_request& request, const url& target) const;
    static void record_client_metrics(string_view method, const http_client_response& response, milliseconds elapsed,
                                      bool transport_failed);

    http_client_response stream_once(const http_client_request& request, int redirect_count,
                                     const http_stream_observer& observer, http_stream_handle* handle,
                                     attempt_failure& failure);
    http_client_response do_request_stream(const http_client_request& request, const http_stream_observer& observer,
                                           http_stream_handle* handle, int redirect_count);

    milliseconds retry_backoff(uint16_t attempt, const http_client_response& response) const;

    bool ensure_connected(const string& host, ports port, bool use_ssl = false);

public:
    explicit http_client(reactor& ioc);

    /**
     * @brief 构造函数
     * @param ioc 异步 I/O 执行上下文
     * @param cfg 客户端配置
     */
    explicit http_client(reactor& ioc, config cfg);

    explicit http_client(reactor& ioc, ssl_context ctx);

    /**
     * @brief 带 SSL 上下文构造
     * @param ioc 异步 I/O 执行上下文
     * @param ctx SSL上下文
     * @param cfg 客户端配置
     */
    explicit http_client(reactor& ioc, ssl_context ctx, config cfg);

    ~http_client();

    http_client(const http_client&) = delete;
    http_client& operator=(const http_client&) = delete;

    http_client(http_client&&) noexcept = delete;
    http_client& operator=(http_client&&) noexcept = delete;

    /**
     * @brief 设置客户端配置
     * @param cfg 新配置
     */
    void set_config(config cfg);

    /**
     * @brief 获取客户端配置
     * @return 配置常量引用
     */
    const config& get_config() const noexcept;

    /**
     * @brief 获取底层常量客户端
     * @return 常量客户端引用
     */
    const client_type& get_client() const noexcept;

    /**
     * @brief 获取底层客户端
     * @return 客户端引用
     */
    client_type& get_client() noexcept;

    /**
     * @brief 设置默认请求头
     * @param key 头名称
     * @param value 头值
     */
    void set_default_header(const string& key, string value);

    /**
     * @brief 移除默认请求头
     * @param key 头名称
     */
    void remove_default_header(const string& key);

    /**
     * @brief 设置最大重定向次数
     * @param max 最大次数
     */
    void set_max_redirects(uint16_t max);

    /**
     * @brief 设置是否跟随重定向
     * @param follow 是否跟随
     */
    void set_follow_redirects(bool follow);

    /**
     * @brief 设置统一超时时间
     * @param timeout 超时时间
     */
    void set_timeout(milliseconds timeout);

    /**
     * @brief 设置协议偏好
     * @param preference HTTP/1.1、HTTP/2、HTTP/3 或自动选择
     */
    void set_preference(protocol_preference preference) noexcept;

    /**
     * @brief 获取协议偏好
     * @return 当前协议偏好
     */
    NEFORCE_NODISCARD protocol_preference preference() const noexcept;

    /**
     * @brief 设置 HTTP 正向代理
     * @param host 代理主机
     * @param port 代理端口
     */
    void set_proxy(string host, ports port);

    /**
     * @brief 设置 HTTP 正向代理及 Basic 认证凭据
     * @param host 代理主机
     * @param port 代理端口
     * @param username 用户名
     * @param password 密码
     */
    void set_proxy(string host, ports port, string username, string password);

    /**
     * @brief 清除代理设置
     */
    void clear_proxy();

    /**
     * @brief 设置代理 Basic 认证凭据
     * @param username 用户名
     * @param password 密码
     *
     * 凭据会在 HTTP 代理请求与 HTTPS CONNECT 隧道中生成 `Proxy-Authorization: Basic ...`，
     * 用户已显式设置 `Proxy-Authorization` 头时不会覆盖。
     */
    void set_proxy_auth(string username, string password);

    /**
     * @brief 清除代理认证凭据
     */
    void clear_proxy_auth();

    /**
     * @brief 设置进度回调
     * @param callback 回调函数
     */
    void set_progress_callback(progress_callback_t callback);

    /**
     * @brief 设置错误回调
     * @param callback 回调函数
     */
    void set_error_callback(error_callback_t callback);

    /**
     * @brief 设置SSL上下文
     * @param ctx SSL上下文
     */
    void set_ssl_context(ssl_context ctx);

    /**
     * @brief 设置是否验证SSL证书
     * @param verify 是否验证
     */
    void set_verify_ssl(bool verify);

    /**
     * @brief 清空Cookie存储
     */
    void clear_cookies();

    /**
     * @brief 设置Cookie
     * @param c Cookie对象
     * @param domain 域名
     * @param path 路径
     */
    void set_cookie(const http_cookie& c, const string& domain, const string& path = "/");

    /**
     * @brief 获取所有Cookie
     * @return Cookie映射
     */
    NEFORCE_NODISCARD flat_unordered_map<string, http_cookie> get_cookies() const;

    /**
     * @brief 发送GET请求
     * @param url 请求URL
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response get(const string& url, const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 发送POST请求
     * @param url 请求URL
     * @param body 请求正文
     * @param content_type Content-Type头值
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response post(const string& url, const string& body = "",
                              const string& content_type = "application/x-www-form-urlencoded",
                              const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 发送POST JSON请求
     * @param url_str 请求URL
     * @param json_body JSON格式的请求正文
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response post_json(const string& url_str, const string& json_body,
                                   const flat_unordered_map<string, string>& headers);

    /**
     * @brief 发送POST表单请求
     * @param url_str 请求URL
     * @param form_data 表单数据键值对
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response post_form(const string& url_str, const flat_unordered_map<string, string>& form_data,
                                   const flat_unordered_map<string, string>& headers);

    /**
     * @brief 发送PUT请求
     * @param url 请求URL
     * @param body 请求正文
     * @param content_type Content-Type头值
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response put(const string& url, const string& body = "",
                             const string& content_type = "application/x-www-form-urlencoded",
                             const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 发送DELETE请求
     * @param url 请求URL
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response del(const string& url, const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 发送HEAD请求
     * @param url 请求URL
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response head(const string& url, const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 发送OPTIONS请求
     * @param url 请求URL
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response options(const string& url, const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 发送PATCH请求
     * @param url 请求URL
     * @param body 请求正文
     * @param content_type Content-Type头值
     * @param headers 自定义请求头
     * @return HTTP响应对象
     */
    http_client_response patch(const string& url, const string& body = "",
                               const string& content_type = "application/x-www-form-urlencoded",
                               const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 发送自定义HTTP请求
     * @param req 请求对象
     * @return 响应对象
     */
    http_client_response request(http_client_request req);

    /**
     * @brief 连接池内快速请求
     * @param req 请求
     * @return 响应
     */
    http_client_response request_fast(const http_client_request& req);

    /**
     * @brief 连接池内原始请求
     * @param req 请求
     * @return 原始响应字节与后端连接可复用状态
     */
    NEFORCE_NODISCARD raw_response request_raw(const http_client_request& req);

    /**
     * @brief 发送已序列化的 HTTP/1.1 请求并读取原始响应
     * @param scheme 后端 scheme
     * @param host 后端主机
     * @param port 后端端口
     * @param raw_request 完整请求字节
     * @param head 是否为 HEAD 请求
     * @return 原始响应字节与连接可复用状态
     */
    NEFORCE_NODISCARD raw_response request_raw(const string& scheme, const string& host, ports port,
                                               string_view raw_request, bool head);

    /**
     * @brief 下载文件
     * @param url 文件URL
     * @param output 输出路径
     * @param is_binary 是否为二进制文件
     * @return 下载成功返回true
     */
    bool download_file(const string& url, path output, bool is_binary = true);

    /**
     * @brief 发送流式请求
     * @param req 请求对象
     * @param observer 响应头与正文片段回调
     * @param handle 可选的取消句柄，必须存活至请求返回
     * @return 响应元信息，`body` 始终为空
     * @throws value_exception 未提供正文回调、流式上传配置无效或在同一客户端回调内重入时抛出
     * @note 已发出的请求不降级，已交付的响应不重试，HTTP/2 和 HTTP/3 的取消通常只终止当前流
     */
    http_client_response request_stream(const http_client_request& req, const http_stream_observer& observer,
                                        http_stream_handle* handle = nullptr);

    /**
     * @brief 异步流式请求
     * @param req 请求对象
     * @param observer 响应头与正文片段回调
     * @param handle 可选的取消句柄，必须存活至 future 就绪
     * @return future 响应元信息
     */
    future<http_client_response> request_stream_async(http_client_request req, const http_stream_observer& observer,
                                                      http_stream_handle* handle = nullptr);

    /**
     * @brief 异步HTTP请求
     * @param req 请求对象
     * @return future响应对象
     */
    future<http_client_response> request_async(http_client_request req);

    /**
     * @brief 关闭连接
     * @throws value_exception 在 HTTP/2 响应回调内调用时抛出
     */
    void close();

    /**
     * @brief 检查是否已连接
     * @return 已连接返回true
     */
    NEFORCE_NODISCARD bool is_connected() const noexcept;
};

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_CLIENT_HPP__
