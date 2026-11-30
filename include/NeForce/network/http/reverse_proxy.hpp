#ifndef NEFORCE_NETWORK_HTTP_REVERSE_PROXY_HPP__
#define NEFORCE_NETWORK_HTTP_REVERSE_PROXY_HPP__
/**
 * @file reverse_proxy.hpp
 * @brief HTTP 反向代理过滤器
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/http/async_filter.hpp"
#include "NeForce/network/http/http_client.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTPFilter HTTP 过滤器
 * @{
 */

/**
 * @struct proxy_backend
 * @brief 反向代理后端服务器配置
 */
struct proxy_backend {
    string host;           ///< 后端主机名或 IP 字面量
    ports port;            ///< 后端端口
    string scheme{"http"}; ///< "http" 或 "https"
    size_t weight{1};      ///< 权重
    bool enabled{true};    ///< 是否启用

    NEFORCE_NODISCARD string to_url(const string& path) const {
        return scheme + "://" + host + ":" + to_string(port.value()) + path;
    }
};

/**
 * @enum proxy_error
 * @brief 反向代理失败类别
 *
 * 用于把内部失败原因映射为网关状态码（RFC 9110 §15.6），
 * 避免把内部异常信息写入对外响应正文。
 */
enum class proxy_error {
    none,            ///< 无失败
    invalid_request, ///< 入站请求不合法
    connect_failed,  ///< 后端连接失败
    send_failed,     ///< 向后端发送请求失败
    receive_failed,  ///< 读取或解析后端响应失败
    timed_out,       ///< 连接、发送或读取超时
    rejected,        ///< 并发或排队上限导致的拒绝
};

/**
 * @struct proxy_forward_options
 * @brief 反向代理转发选项
 *
 * 描述一次转发在协议层需要的全部配置，供纯函数形式的转发构造器使用。
 */
struct proxy_forward_options {
    string via_pseudonym{"NexusForce"};   ///< Via 头中使用的 pseudonym
    string via_protocol{"1.1"};           ///< Via 头中使用的 received-protocol
    bool trust_forwarded_headers{false};  ///< 是否信任入站 X-Forwarded-For
    bool passthrough_host_header{false};  ///< 是否透传入站 Host
    bool head_request{false};             ///< 是否为 HEAD 请求（响应不携带正文）
    bool close_after_send{false};         ///< 是否在响应后关闭前端连接（原始字节透传时生效）
    vector<string> skip_response_headers; ///< 需要从上游响应中删除的头字段名（大小写不敏感）
    function<void(flat_unordered_map<string, string>&)> header_rewrite; ///< 请求头重写回调
};


/**
 * @class reverse_proxy_filter
 * @brief HTTP反向代理过滤器
 *
 * 将匹配的请求转发到后端服务器，并将响应返回给客户端。
 * 支持请求头重写、响应头过滤、超时控制。
 *
 * 使用示例：
 * @code
 * reverse_proxy_filter proxy;
 * proxy.add_backend({"api-backend", ports(8080)});
 * proxy.set_path_prefix("/api");  // 仅代理 /api/ * 路径
 * router.use(make_unique<reverse_proxy_filter>(move(proxy)));
 * @endcode
 */
class NEFORCE_API reverse_proxy_filter final : public async_filter {
public:
    /**
     * @brief 反向代理连接池统计
     */
    struct stats {
        uint64_t requests{0};            ///< 代理请求数
        uint64_t backend_connections{0}; ///< 新建后端连接数
        uint64_t pool_waits{0};          ///< 连接池等待次数
        uint64_t queue_rejections{0};    ///< 排队上限拒绝次数
        uint64_t direct_requests{0};     ///< 同进程 direct-backend 请求数
        uint32_t pool_wait_p99_us{0};    ///< 连接池等待 p99（微秒）
        uint64_t async_requests{0};      ///< 异步远程代理请求数
        uint64_t async_connections{0};   ///< 异步远程代理新建后端连接数
        uint64_t async_errors{0};        ///< 异步远程代理传输错误数
    };

public:
    /// 请求头重写回调
    using header_rewrite_cb = function<void(flat_unordered_map<string, string>&)>;
    /// 后端选择回调
    using backend_selector_cb = function<proxy_backend(const http_request&)>;
    /// 同进程后端处理回调，返回前必须填充 response
    using direct_backend_handler = function<void(http_request&, http_response&)>;

    milliseconds connect_timeout{5000};     ///< 连接超时
    milliseconds send_timeout{5000};        ///< 发送超时
    milliseconds receive_timeout{30000};    ///< 接收超时
    bool follow_redirects{false};           ///< 是否跟随重定向
    bool passthrough_host_header{false};    ///< 是否保持原始 Host 头
    size_t max_idle_connections{32};        ///< 每个后端保留的最大空闲连接数
    size_t max_connections_per_backend{0};  ///< 每个后端最大并发连接数（0=不限制）
    size_t max_queue_per_backend{0};        ///< 每个后端超过并发上限时的最大排队数（0=不限制）
    size_t max_h2c_upgrades{32};            ///< 最大 h2c 升级连接数
    bool verify_backend_ssl{true};          ///< 是否校验 HTTPS 后端证书
    bool raw_response_passthrough{false};   ///< 是否直接透传后端原始响应
    bool enable_thread_local_clients{true}; ///< 前端 worker 线程本地复用后端连接
    bool enable_async_backend{true};        ///< 是否为 async_filter 提供事件驱动后端
    size_t async_max_idle_connections{32};  ///< 异步后端连接池空闲连接上限
    bool trust_forwarded_headers{false};    ///< 是否信任入站 X-Forwarded-For
    string via_pseudonym{"NexusForce"};     ///< Via 头中使用的 pseudonym
    bool enable_connect_tunnel{false};      ///< 是否允许 CONNECT 隧道
    vector<string> connect_targets;         ///< CONNECT 目标白名单
    direct_backend_handler direct_backend;  ///< 同进程直接后端，为空时走远程代理

    size_t async_max_response_size{static_cast<size_t>(64UL) * 1024UL * 1024UL}; ///< 异步后端响应最大字节数

    /**
     * @brief 构造函数
     * @param ctx 异步 I/O 执行上下文
     */
    explicit reverse_proxy_filter(reactor& ctx);

    /**
     * @brief 构造函数
     * @param ctx 异步 I/O 执行上下文
     * @param host 主机名或IP地址
     * @param port 端口
     * @param scheme 协议
     */
    reverse_proxy_filter(reactor& ctx, string host, ports port, string scheme = "http");

    /**
     * @brief 析构过滤器并关闭空闲异步后端连接
     */
    ~reverse_proxy_filter() noexcept override;

    /**
     * @brief 添加后端服务器
     */
    void add_backend(proxy_backend backend);

    /**
     * @brief 设置路径前缀匹配
     */
    void set_path_prefix(string prefix);

    /**
     * @brief 设置自定义后端选择器
     */
    void set_backend_selector(backend_selector_cb selector);

    /**
     * @brief 设置请求头重写回调
     */
    void set_header_rewrite(header_rewrite_cb cb);

    /**
     * @brief 添加不透传的响应头
     */
    void add_skip_response_header(string header);

    /**
     * @brief 判断 CONNECT 目标是否被允许
     * @param target CONNECT 请求目标
     * @return 命中白名单返回 true
     */
    NEFORCE_NODISCARD bool is_connect_target_allowed(string_view target) const;

    /**
     * @brief 关闭并清空所有后端空闲连接
     */
    void close_idle_connections();

    /**
     * @brief 获取连接池统计
     * @return 请求数、新建后端连接数、等待次数与排队拒绝次数
     */
    NEFORCE_NODISCARD stats stats_collect() const;

    bool pre_filter(http_request& request, http_response& response) override;

    /**
     * @brief 异步预处理
     * @param request HTTP请求
     * @param response HTTP响应
     * @param ctx 请求上下文
     * @param next 完成回调
     */
    void pre_filter_async(http_request& request, http_response& response, http_context& ctx,
                          next_callback next) override;

    void do_filter(http_request& request, http_response& response) override {}
    NEFORCE_NODISCARD string name() const override { return "reverse_proxy_filter"; }

private:
    reactor* ctx_{nullptr};
    vector<proxy_backend> backends_;
    string path_prefix_;
    backend_selector_cb selector_;
    header_rewrite_cb header_rewrite_;
    vector<string> skip_resp_headers_;
    mutable mutex mutex_;
    size_t rr_counter_{0}; ///< 轮询计数器

    struct backend_state {
        size_t active{0};  ///< 已借出的连接数
        size_t waiting{0}; ///< 等待连接的请求数
    };

    flat_unordered_map<string, vector<unique_ptr<http_client>>> idle_clients_; ///< 按后端复用的连接池
    flat_unordered_map<string, backend_state> backend_states_;                 ///< 后端并发/排队状态
    mutable mutex pool_mutex_;                                                 ///< 连接池互斥锁
    condition_variable pool_cv_;                                               ///< 连接池等待条件变量
    atomic<uint64_t> request_count_{0};
    atomic<uint64_t> backend_connection_count_{0};
    atomic<uint64_t> pool_wait_count_{0};
    atomic<uint64_t> queue_rejection_count_{0};
    atomic<uint64_t> direct_request_count_{0};
    vector<uint32_t> pool_wait_us_;

    struct sync_backend_result;
    struct reverse_proxy_async_state;

    mutable mutex async_mutex_;                         ///< 保护异步状态初始化
    shared_ptr<reverse_proxy_async_state> async_state_; ///< 异步后端连接池

    proxy_backend select_backend(const http_request& request);
    NEFORCE_NODISCARD shared_ptr<reverse_proxy_async_state> ensure_async_state();
    NEFORCE_NODISCARD proxy_forward_options forward_options(const http_request& request) const;
    bool should_proxy(const string& path) const;
    sync_backend_result forward_sync(const proxy_backend& backend, const http_request& request);
    void copy_response(http_client_response&& from, http_response& to, const proxy_forward_options& options);
    void apply_response_skip_headers(http_response& response) const;
    NEFORCE_NODISCARD bool reject_invalid_request(const http_request& request, http_response& response) const;
    NEFORCE_NODISCARD bool handle_connect(const http_request& request, http_response& response) const;

    NEFORCE_NODISCARD const string& backend_key(const proxy_backend& backend) const;
    NEFORCE_NODISCARD http_client::config backend_client_config() const;
    NEFORCE_NODISCARD unique_ptr<http_client> acquire_backend_client(const proxy_backend& backend);
    void release_backend_client(const proxy_backend& backend, unique_ptr<http_client> client);

    // TODO: WebSocket proxy — tunnel WebSocket connections through to backend with bidirectional frame forwarding
    // TODO: Response body transformation — modify/rewrite proxied response bodies (e.g., URL rewriting for CDN paths)
};


NEFORCE_BEGIN_INNER__
NEFORCE_NODISCARD NEFORCE_API http_status proxy_error_status(proxy_error error) noexcept;
NEFORCE_NODISCARD NEFORCE_API string proxy_error_body(proxy_error error);
NEFORCE_API void set_proxy_error_response(http_response& response, proxy_error error);
NEFORCE_NODISCARD NEFORCE_API const vector<string>& hop_by_hop_header_names();
NEFORCE_NODISCARD NEFORCE_API bool is_hop_by_hop_header(string_view name);
NEFORCE_NODISCARD NEFORCE_API vector<string> connection_option_tokens(string_view connection_value);
NEFORCE_API void strip_hop_by_hop_headers(flat_unordered_map<string, string>& headers);
NEFORCE_NODISCARD NEFORCE_API string append_via_value(string_view existing, string_view pseudonym,
                                                      string_view protocol = "1.1");
NEFORCE_API void append_via_header(flat_unordered_map<string, string>& headers, string_view pseudonym);

NEFORCE_NODISCARD NEFORCE_API optional<string> build_origin_form_target(string_view path, string_view query);
NEFORCE_NODISCARD NEFORCE_API bool has_ambiguous_request_framing(const http_request& request) noexcept;
NEFORCE_NODISCARD NEFORCE_API string build_forward_request(const proxy_backend& backend, const http_request& request,
                                                           const proxy_forward_options& options);
NEFORCE_NODISCARD NEFORCE_API vector<http_cookie> collect_set_cookies(const vector<string>& values);
NEFORCE_API void build_forward_response(http_client_response&& from, http_response& to,
                                        const proxy_forward_options& options);
NEFORCE_NODISCARD NEFORCE_API optional<string> sanitize_raw_response(string_view raw,
                                                                     const proxy_forward_options& options);
NEFORCE_NODISCARD NEFORCE_API proxy_error classify_proxy_failure(milliseconds elapsed,
                                                                 milliseconds timeout_budget) noexcept;
NEFORCE_END_INNER__

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_REVERSE_PROXY_HPP__
