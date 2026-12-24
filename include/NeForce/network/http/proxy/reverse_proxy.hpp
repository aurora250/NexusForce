#ifndef NEFORCE_NETWORK_HTTP_REVERSE_PROXY_HPP__
#define NEFORCE_NETWORK_HTTP_REVERSE_PROXY_HPP__
/**
 * @file reverse_proxy.hpp
 * @brief HTTP 反向代理过滤器
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/core/thread/thread.hpp"
#include "NeForce/core/time/clocks.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/network/http/async_filter.hpp"
#include "NeForce/network/http/http_client.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

class NEFORCE_API http_server;
class NEFORCE_API load_balancer;
struct proxy_tls_lifetime;
struct proxy_thread_client_slot;


/**
 * @struct proxy_cancel_token
 * @brief 反向代理请求取消令牌
 *
 * 可放入 http_request::context，在连接池排队等待和发送前后检查，
 * 用于把客户端断连/超时等生命周期信号传递给代理。
 */
struct proxy_cancel_token {
    atomic<bool> cancelled{false}; ///< 是否已请求取消

    /**
     * @brief 请求取消
     */
    void cancel() noexcept { cancelled.store(true, memory_order_relaxed); }

    /**
     * @brief 是否已请求取消
     */
    NEFORCE_NODISCARD bool is_cancelled() const noexcept { return cancelled.load(memory_order_relaxed); }
};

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
    circuit_open,    ///< 后端熔断器打开导致的拒绝
    cancelled,       ///< 请求被取消
};

/**
 * @enum circuit_state
 * @brief 熔断器状态
 */
enum class circuit_state {
    closed,    ///< 关闭：正常放行请求
    open,      ///< 打开：直接拒绝请求
    half_open, ///< 半开：仅放行有限数量的探测请求
};


/**
 * @class proxy_circuit_breaker
 * @brief 单后端熔断器
 *
 * 使用示例：
 * @code
 * proxy_circuit_breaker breaker;
 * breaker.failure_threshold = 5;
 * breaker.recovery_timeout = milliseconds(3000);
 * if (breaker.allow_request()) {
 *     const bool ok = call_backend();
 *     ok ? breaker.record_success() : breaker.record_failure();
 * }
 * @endcode
 */
class NEFORCE_API proxy_circuit_breaker {
public:
    size_t failure_threshold{5};         ///< 连续失败达到该值后打开，0 表示禁用熔断
    milliseconds recovery_timeout{5000}; ///< 打开后经过该时长进入半开
    size_t half_open_max_requests{1};    ///< 半开状态同时放行的探测请求数，0 视为 1

    proxy_circuit_breaker();

    /**
     * @brief 更新熔断策略
     * @param failure_threshold 连续失败阈值，0 表示禁用
     * @param cooldown 打开到半开的冷却时长
     * @param probes 半开探测并发上限，0 视为 1
     */
    void set_policy(size_t failure_threshold, milliseconds cooldown, size_t probes);

    /**
     * @brief 判断当前是否放行请求
     * @param now 当前时间
     * @return 放行返回 true
     * @note 半开状态下每次放行都会占用一个探测名额，调用方必须调用 record_success 或 record_failure 归还名额
     */
    NEFORCE_NODISCARD bool allow_request(steady_clock::time_point now = steady_clock::now());

    /**
     * @brief 记录一次成功请求
     * @param now 当前时间
     * @note 成功后熔断器回到 closed 并清零失败计数
     */
    void record_success(steady_clock::time_point now = steady_clock::now());

    /**
     * @brief 记录一次失败请求
     * @param now 当前时间
     * @note 半开状态下探测失败会立即重新打开熔断器
     */
    void record_failure(steady_clock::time_point now = steady_clock::now());

    /**
     * @brief 查询当前状态
     * @param now 当前时间
     * @return 当前熔断状态
     */
    NEFORCE_NODISCARD circuit_state state(steady_clock::time_point now = steady_clock::now()) const;

    /**
     * @brief 归还半开状态下的探测名额且不改变熔断状态
     * @param now 当前时间
     */
    void release_probe(steady_clock::time_point now = steady_clock::now());

    /**
     * @brief 重置为 closed 并清零计数
     */
    void reset();

    /**
     * @brief 获取当前连续失败计数
     * @return 连续失败次数
     */
    NEFORCE_NODISCARD size_t consecutive_failures() const;

private:
    mutable mutex mutex_;
    mutable circuit_state state_{circuit_state::closed};
    mutable size_t failures_{0};
    mutable size_t half_open_inflight_{0};
    mutable steady_clock::time_point open_since_;
};


/**
 * @struct proxy_rewrite_rule
 * @brief 响应改写使用的字面替换规则
 */
struct proxy_rewrite_rule {
    string from; ///< 被替换的原始文本，空字符串规则会被忽略
    string to;   ///< 替换后的文本
};

/**
 * @struct proxy_response_transform
 * @brief 反向代理响应转换配置
 *
 * 提供有限、可预期的响应改写能力。
 */
struct proxy_response_transform {
    bool rewrite_location{false};             ///< 是否把匹配后端 origin 的绝对 Location 改写为 public_origin
    bool rewrite_cookies{false};              ///< 是否改写 Set-Cookie 的 Domain/Path
    bool rewrite_body_urls{false};            ///< 是否对允许的内容类型做正文字面替换
    string public_origin;                     ///< 前端公开 origin，为空时由入站 scheme+Host 推导
    string backend_origin;                    ///< 后端公开 origin，为空时由后端端点推导
    string cookie_domain;                     ///< Set-Cookie 的新 Domain，为空表示清空 Domain 转为 host-only
    string cookie_path;                       ///< Set-Cookie 的新 Path，为空表示保留原 Path
    vector<proxy_rewrite_rule> rewrite_rules; ///< 字面替换规则，按顺序应用于 Location 与正文
    byte_size max_body_size{2_MB};            ///< 允许改写正文的最大字节数，超过则跳过
    vector<string> allowed_content_types;     ///< 允许改写正文的 Content-Type，为空时使用内置文本类型集合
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
        uint64_t requests{0};                ///< 代理请求数
        uint64_t backend_connections{0};     ///< 新建后端连接数
        uint64_t pool_waits{0};              ///< 连接池等待次数
        uint64_t queue_rejections{0};        ///< 排队上限拒绝次数
        uint64_t direct_requests{0};         ///< 同进程 direct-backend 请求数
        microseconds pool_wait_p99{0};       ///< 连接池等待 p99
        uint64_t async_requests{0};          ///< 异步远程代理请求数
        uint64_t async_connections{0};       ///< 异步远程代理新建后端连接数
        uint64_t async_errors{0};            ///< 异步远程代理传输错误数
        uint64_t circuit_open_rejections{0}; ///< 熔断打开导致的拒绝次数
        uint64_t circuit_opens{0};           ///< 熔断打开次数
        uint64_t idle_evictions{0};          ///< 空闲连接淘汰次数
        uint64_t pool_size{0};               ///< 当前空闲连接数，同步与异步池合计
    };

public:
    /// 请求头重写回调
    using header_rewrite_callback = function<void(flat_unordered_map<string, string>&)>;
    /// 后端选择回调
    using backend_selector_callback = function<proxy_backend(const http_request&)>;
    /// 同进程后端处理回调，返回前必须填充 response
    using direct_backend_callback = function<void(http_request&, http_response&)>;
    /// 取消检查回调，返回 true 表示当前请求应放弃
    using cancel_check = function<bool()>;

    milliseconds connect_timeout{5000};       ///< 连接超时
    milliseconds send_timeout{5000};          ///< 发送超时
    milliseconds receive_timeout{30000};      ///< 接收超时
    milliseconds pool_wait_timeout{30000};    ///< 连接池排队等待超时，0 表示不限制
    milliseconds idle_timeout{60000};         ///< 空闲连接淘汰时间，0 表示不淘汰
    bool follow_redirects{false};             ///< 是否跟随重定向
    bool passthrough_host_header{false};      ///< 是否保持原始 Host 头
    size_t max_idle_connections{32};          ///< 每个后端保留的最大空闲连接数
    size_t max_connections_per_backend{64};   ///< 每个后端最大并发连接数，0 表示不限制
    size_t max_queue_per_backend{128};        ///< 每个后端超过并发上限时的最大排队数，0 表示不限制
    size_t failure_threshold{5};              ///< 熔断连续失败阈值，0 表示禁用熔断
    milliseconds recovery_timeout{5000};      ///< 熔断打开到半开的冷却时长
    size_t half_open_max_requests{1};         ///< 半开状态允许的探测请求数
    size_t max_h2c_upgrades{32};              ///< 最大 h2c 升级连接数
    bool verify_backend_ssl{true};            ///< 是否校验 HTTPS 后端证书
    bool raw_response_passthrough{false};     ///< 是否直接透传后端原始响应
    bool enable_thread_local_clients{true};   ///< 前端 worker 线程本地复用后端连接
    bool enable_async_backend{true};          ///< 是否为 async_filter 提供事件驱动后端
    size_t async_max_idle_connections{32};    ///< 异步后端连接池空闲连接上限
    bool trust_forwarded_headers{false};      ///< 是否信任入站 X-Forwarded-For
    string via_pseudonym{"NexusForce"};       ///< Via 头中使用的 pseudonym
    bool enable_connect_tunnel{false};        ///< 是否允许 CONNECT 隧道
    vector<string> connect_targets;           ///< CONNECT 目标白名单
    direct_backend_callback direct_backend;   ///< 同进程直接后端，为空时走远程代理
    byte_size async_max_response_size{64_MB}; ///< 异步后端响应最大字节数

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
    void set_backend_selector(backend_selector_callback selector);

    /**
     * @brief 设置请求头重写回调
     */
    void set_header_rewrite(header_rewrite_callback rewriter);

    /**
     * @brief 添加不透传的响应头
     */
    void add_skip_response_header(string header);

    /**
     * @brief 设置响应转换配置
     * @param transform 转换配置
     * @note 启用任一转换项后，raw_response_passthrough 会被忽略
     * @warning 转换需要解析响应头部与正文，无法在原始字节透传模式下进行
     */
    void set_response_transform(proxy_response_transform transform);

    /**
     * @brief 设置过滤器级取消检查回调
     * @param check 返回 true 时放弃等待/请求，在线程间调用时回调必须自行保证线程安全
     */
    void set_cancel_check(cancel_check check);

    /**
     * @brief 设置负载均衡健康状态来源
     * @param balancer 负载均衡器，为空表示不使用外部健康状态
     * @note 选择后端时会跳过 balancer 标记为不健康的后端
     */
    void set_load_balancer(shared_ptr<load_balancer> balancer);

    /**
     * @brief 请求上下文中保存取消令牌的键
     */
    NEFORCE_NODISCARD static const string& cancel_token_context_key();

    /**
     * @brief 把取消令牌绑定到请求上下文
     * @param request 目标请求
     * @param token 取消令牌
     */
    static void attach_cancel_token(http_request& request, shared_ptr<proxy_cancel_token> token);

    /**
     * @brief 从请求上下文取出取消令牌
     * @param request 请求
     * @return 未绑定返回空
     */
    NEFORCE_NODISCARD static shared_ptr<proxy_cancel_token> request_cancel_token(const http_request& request);

    /**
     * @brief 把本过滤器的 CONNECT 策略应用到 HTTP 服务器
     * @param server 目标服务器
     */
    void apply_connect_policy(http_server& server) const;

    /**
     * @brief 获取响应转换配置
     * @return 当前配置的副本
     */
    NEFORCE_NODISCARD proxy_response_transform response_transform_config() const;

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
    backend_selector_callback selector_;
    header_rewrite_callback header_rewriter_;
    vector<string> skip_resp_headers_;
    mutable mutex mutex_;
    size_t rr_counter_{0}; ///< 轮询计数器

    struct idle_client {
        unique_ptr<http_client> client;      ///< 空闲连接
        steady_clock::time_point idle_since; ///< 进入空闲池的时刻
    };

    struct backend_state {
        size_t active{0};  ///< 已借出的连接数
        size_t waiting{0}; ///< 等待连接的请求数
    };

    mutable flat_unordered_map<string, vector<idle_client>> idle_clients_;           ///< 按后端复用的空闲连接池
    flat_unordered_map<string, backend_state> backend_states_;                       ///< 后端并发/排队状态
    mutable flat_unordered_map<string, shared_ptr<proxy_circuit_breaker>> circuits_; ///< 按后端隔离的熔断器
    mutable mutex pool_mutex_;                                                       ///< 连接池互斥锁
    mutable mutex circuit_mutex_;                                                    ///< 熔断器映射互斥锁
    condition_variable pool_cv_;                                                     ///< 连接池等待条件变量
    atomic<uint64_t> request_count_{0};
    atomic<uint64_t> backend_connection_count_{0};
    atomic<uint64_t> pool_wait_count_{0};
    atomic<uint64_t> queue_rejection_count_{0};
    atomic<uint64_t> direct_request_count_{0};
    mutable atomic<uint64_t> circuit_rejection_count_{0};
    mutable atomic<uint64_t> circuit_open_count_{0};
    mutable atomic<uint64_t> idle_eviction_count_{0};
    vector<uint32_t> pool_wait_us_;

    struct sync_backend_result;
    struct reverse_proxy_async_state;

    mutable mutex async_mutex_;                         ///< 保护异步状态初始化
    shared_ptr<reverse_proxy_async_state> async_state_; ///< 异步后端连接池
    atomic<bool> stopping_{false};                      ///< 过滤器正在关闭
    shared_ptr<load_balancer> health_source_;           ///< 外部健康状态来源
    cancel_check cancel_check_;                         ///< 过滤器级取消检查

    mutable mutex tls_mutex_;                                      ///< 保护线程本地连接槽注册表
    mutable vector<weak_ptr<proxy_thread_client_slot>> tls_slots_; ///< 活跃的线程本地连接槽
    shared_ptr<proxy_tls_lifetime> tls_lifetime_;                  ///< 过滤器生命周期标记

    mutable mutex reaper_mutex_;   ///< 保护空闲连接回收线程状态
    condition_variable reaper_cv_; ///< 回收线程等待条件
    thread reaper_thread_;         ///< 空闲连接回收线程
    bool reaper_started_{false};   ///< 回收线程是否已启动
    bool reaper_stop_{false};      ///< 回收线程是否停止

    proxy_backend select_backend(const http_request& request);
    NEFORCE_NODISCARD shared_ptr<reverse_proxy_async_state> ensure_async_state();
    NEFORCE_NODISCARD proxy_forward_options forward_options(const http_request& request) const;
    bool should_proxy(const string& path) const;
    sync_backend_result forward_sync(const proxy_backend& backend, const http_request& request,
                                     const cancel_check& cancelled);
    void copy_response(http_client_response&& from, http_response& to, const proxy_forward_options& options);
    void apply_response_skip_headers(http_response& response) const;
    NEFORCE_NODISCARD bool reject_invalid_request(const http_request& request, http_response& response) const;
    NEFORCE_NODISCARD bool handle_connect(const http_request& request, http_response& response) const;

    NEFORCE_NODISCARD const string& backend_key(const proxy_backend& backend) const;
    NEFORCE_NODISCARD http_client::config backend_client_config() const;
    NEFORCE_NODISCARD unique_ptr<http_client>
    acquire_backend_client(const proxy_backend& backend, const cancel_check& cancelled, bool& was_cancelled);
    void release_backend_client(const proxy_backend& backend, unique_ptr<http_client> client);
    void purge_expired_idle() const;
    void ensure_reaper_started();
    void stop_reaper();
    void reaper_loop();
    NEFORCE_NODISCARD size_t idle_pool_size() const;
    NEFORCE_NODISCARD bool breaker_allows(const string& key) const;
    void breaker_record(const string& key, bool success) const;
    void breaker_release_probe(const string& key) const;

    proxy_response_transform response_transform_;
    NEFORCE_NODISCARD static bool response_transform_enabled(const proxy_response_transform& transform) noexcept;
    NEFORCE_NODISCARD static string resolve_public_origin(const http_request& request,
                                                          const proxy_response_transform& transform);
    NEFORCE_NODISCARD static string resolve_backend_origin(const proxy_backend& backend,
                                                           const proxy_response_transform& transform);
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_REVERSE_PROXY_HPP__
