#ifndef NEFORCE_NETWORK_HTTP_HTTP_CLIENT_POOL_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_CLIENT_POOL_HPP__

/**
 * @file http_client_pool.hpp
 * @brief HTTP 客户端连接池与熔断器
 */

#include "NeForce/network/http/http_client.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @enum http_circuit_state
 * @brief 熔断状态
 */
enum class http_circuit_state : uint8_t {
    closed = 0,   ///< 正常
    open = 1,     ///< 熔断
    half_open = 2 ///< 半开探测
};

/**
 * @class http_circuit_breaker
 * @brief 连续失败熔断器
 */
class NEFORCE_API http_circuit_breaker {
private:
    size_t failure_threshold_;
    milliseconds open_duration_;
    size_t half_open_max_;
    http_circuit_state state_ = http_circuit_state::closed;
    size_t failures_ = 0;
    size_t half_open_in_flight_ = 0;
    steady_clock::time_point opened_at_;

public:
    /**
     * @brief 构造熔断器
     * @param failure_threshold 连续失败阈值
     * @param open_duration 熔断保持时长
     * @param half_open_max 半开状态允许的最大并发探测数
     */
    explicit http_circuit_breaker(size_t failure_threshold = 5, milliseconds open_duration = milliseconds(5000),
                                  size_t half_open_max = 1);

    /**
     * @brief 申请一次调用许可
     * @return 允许调用返回 true
     */
    NEFORCE_NODISCARD bool allow();

    /**
     * @brief 记录成功
     */
    void on_success();

    /**
     * @brief 记录失败
     */
    void on_failure();

    /**
     * @brief 归还一次已申请的半开探测许可
     */
    void release_permit();

    NEFORCE_NODISCARD http_circuit_state state() const noexcept { return state_; }

    NEFORCE_NODISCARD size_t failures() const noexcept { return failures_; }
};


/**
 * @struct http_client_pool_config
 * @brief 连接池与熔断配置
 */
struct NEFORCE_API http_client_pool_config {
    size_t max_connections_per_host{8};      ///< 每个 host 的最大连接数
    size_t max_idle_connections_per_host{2}; ///< 每个 host 保留的最大空闲连接数
    milliseconds idle_timeout{60000};        ///< 空闲连接淘汰时长
    size_t failure_threshold{5};             ///< 连续失败熔断阈值
    milliseconds open_duration{5000};        ///< 熔断保持时长
    size_t half_open_max_requests{1};        ///< 半开状态最大并发探测数
    size_t max_hosts{4096};                  ///< 全局 host 条目上限
    size_t max_total_connections{1024};      ///< 全局连接上限
};

/**
 * @struct http_client_pool_stats
 * @brief 连接池统计快照
 */
struct NEFORCE_API http_client_pool_stats {
    uint64_t requests{0};         ///< 请求总数
    uint64_t reuses{0};           ///< 复用空闲连接次数
    uint64_t created{0};          ///< 新建连接数
    uint64_t evicted_idle{0};     ///< 空闲淘汰数
    uint64_t rejected_pool{0};    ///< 连接池上限拒绝数
    uint64_t rejected_circuit{0}; ///< 熔断拒绝数
    size_t hosts{0};              ///< host 数
    size_t idle_connections{0};   ///< 当前空闲连接数
    size_t total_connections{0};  ///< 当前连接总数
};

/**
 * @class http_client_pool
 * @brief HTTP 客户端连接池
 *
 * 每个 host 独立维护空闲连接、连接上限与熔断状态。
 *
 * @note 5xx 与传输异常计入熔断，4xx 视为成功
 */
class NEFORCE_API http_client_pool {
public:
    /**
     * @brief 按固定并发数创建默认配置连接池
     * @param ioc 异步 I/O 执行上下文
     * @param size 每 host 最大连接数
     * @param config 客户端配置
     */
    http_client_pool(reactor& ioc, size_t size, http_client::config config = {});

    /**
     * @brief 构造连接池
     * @param ioc 异步 I/O 执行上下文
     * @param pool_config 连接池与熔断配置
     * @param config 客户端配置
     */
    http_client_pool(reactor& ioc, const http_client_pool_config& pool_config, http_client::config config = {});

    ~http_client_pool();

    http_client_pool(const http_client_pool&) = delete;
    http_client_pool& operator=(const http_client_pool&) = delete;
    http_client_pool(http_client_pool&&) noexcept = delete;
    http_client_pool& operator=(http_client_pool&&) noexcept = delete;

    /**
     * @brief 发送请求，5xx/传输失败计入熔断
     * @param request 请求
     * @return 响应，熔断或池满时返回 503
     */
    NEFORCE_NODISCARD http_client_response request(const http_client_request& request);

    /**
     * @brief 淘汰所有 host 的过期空闲连接
     */
    void prune();

    /**
     * @brief 获取统计快照
     * @return 统计
     */
    NEFORCE_NODISCARD http_client_pool_stats stats() const;

    NEFORCE_NODISCARD http_circuit_state state(const string& host);

private:
    struct impl;
    unique_ptr<impl> impl_;
};

/** @} */ // HTTP

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
