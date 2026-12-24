#ifndef NEFORCE_NETWORK_HTTP_LOAD_BALANCER_HPP__
#define NEFORCE_NETWORK_HTTP_LOAD_BALANCER_HPP__

/**
 * @file load_balancer.hpp
 * @brief HTTP 负载均衡管理器
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/time/duration.hpp"
#include "NeForce/network/http/http_constants.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @class load_balancer
 * @brief HTTP负载均衡管理器
 *
 * 管理多个后端节点，按策略分发请求。
 * 支持主动健康检查和故障转移。
 *
 * 使用示例：
 * @code
 * load_balancer lb;
 * lb.add_backend({"web1", ports(8080)});
 * lb.add_backend({"web2", ports(8080)});
 * lb.set_strategy(load_balancer::strategy::least_connections);
 *
 * auto backend = lb.acquire_backend();
 * if (backend) {
 *     // 转发请求到 backend
 *     lb.release_backend(backend);  // 请求完成后调用
 * }
 * @endcode
 */
class NEFORCE_API load_balancer {
public:
    /**
     * @enum strategy
     * @brief 负载均衡策略
     */
    enum class strategy : uint8_t {
        round_robin,       ///< 轮询
        least_connections, ///< 最少连接
        weighted,          ///< 加权轮询
        random             ///< 随机
    };

    /**
     * @struct backend
     * @brief 负载均衡后端节点
     */
    struct NEFORCE_API backend {
        string host;                               ///< 后端主机
        ports port;                                ///< 后端端口
        string scheme{"http"};                     ///< 协议方案
        size_t weight{1};                          ///< 加权轮询权重
        atomic<size_t> active_connections{0};      ///< 当前活跃连接数
        atomic<bool> healthy{true};                ///< 是否健康
        atomic<milliseconds> last_health_check{0}; ///< 上次健康检查时间
        atomic<size_t> consecutive_failures{0};    ///< 连续失败次数

        backend() = default;
        backend(string h, ports p, string s = "http", size_t w = 1);

        backend(const backend&) = delete;
        backend& operator=(const backend&) = delete;
        backend(backend&&) noexcept = default;
        backend& operator=(backend&&) noexcept = default;
    };

public:
    using health_check_handler = function<bool(const backend&)>;
    using failover_attempt_handler = function<bool(const shared_ptr<backend>& backend, bool& connection_failed)>;

private:
    vector<shared_ptr<backend>> backends_; ///< 活跃后端
    strategy strategy_{strategy::round_robin};
    mutable mutex mutex_;
    atomic<size_t> rr_counter_{0};

    atomic<size_t> max_failures_{3};            ///< 连续失败次数阈值
    milliseconds health_check_interval_{10000}; ///< 健康检查间隔
    milliseconds health_check_timeout_{3000};   ///< 健康检查超时
    health_check_handler health_checker_;       ///< 自定义健康检查

    struct health_pool;
    shared_ptr<health_pool> health_pool_; ///< 有界健康检查线程池

    NEFORCE_NODISCARD shared_ptr<backend> select_round_robin();
    NEFORCE_NODISCARD shared_ptr<backend> select_least_connections();
    NEFORCE_NODISCARD shared_ptr<backend> select_weighted();
    NEFORCE_NODISCARD shared_ptr<backend> select_random();
    NEFORCE_NODISCARD bool run_health_check(const health_check_handler& checker,
                                            const shared_ptr<load_balancer::backend>& backend,
                                            milliseconds timeout) const;

public:
    load_balancer();
    ~load_balancer();

    load_balancer(const load_balancer&) = delete;
    load_balancer& operator=(const load_balancer&) = delete;

    /**
     * @brief 添加后端节点
     * @param backend 后端节点
     */
    void add_backend(backend backend);

    /**
     * @brief 移除后端节点
     * @param host 主机
     * @param port 端口
     */
    void remove_backend(const string& host, ports port);

    /**
     * @brief 设置负载均衡策略
     * @param s 负载均衡策略
     */
    void set_strategy(strategy s);

    /**
     * @brief 设置健康检查回调
     * @param handler 健康检查回调
     */
    void set_health_check(health_check_handler handler);

    /**
     * @brief 设置容忍的最大连续失败次数
     * @param max 容忍的最大连续失败次数
     */
    void set_max_failures(size_t max);

    /**
     * @brief 设置健康检查间隔
     * @param ms 健康检查间隔
     */
    void set_health_check_interval(milliseconds ms);

    /**
     * @brief 设置健康检查超时
     * @param ms 健康检查超时
     */
    void set_health_check_timeout(milliseconds ms);

    /**
     * @brief 获取后端节点
     * @return 选中节点的共享指针，无可选节点返回空指针
     */
    NEFORCE_NODISCARD shared_ptr<backend> acquire_backend();

    /**
     * @brief 释放后端节点
     * @param backend 后端节点
     */
    static void release_backend(const shared_ptr<backend>& backend) noexcept;

    /**
     * @brief 标记后端请求失败
     * @param backend acquire_backend() 返回的节点
     */
    void mark_failure(const shared_ptr<backend>& backend);

    /**
     * @brief 运行健康检查
     *
     * 成功探测会恢复节点并清零连续失败计数；失败探测累计连续失败次数，达到阈值后标记为不健康。
     */
    void run_health_checks();

    /**
     * @brief 带故障转移的请求执行辅助
     * @param method 请求方法
     * @param max_attempts 最大尝试次数
     * @param attempt 单次尝试回调
     * @param retry_non_idempotent 是否允许非幂等方法重试
     * @return 任意一次尝试成功返回true
     */
    bool execute_with_failover(const http_method& method, size_t max_attempts, const failover_attempt_handler& attempt,
                               bool retry_non_idempotent = false);

    /**
     * @brief 获取后端主机列表快照
     */
    vector<string> backend_hosts() const;

    /**
     * @brief 获取后端数量
     */
    size_t backend_count() const;

    /**
     * @brief 获取当前策略
     */
    strategy lb_strategy() const;

    /**
     * @brief 获取健康节点数
     */
    size_t healthy_count() const;

    /**
     * @brief 查询指定后端是否健康
     * @param host 后端主机
     * @param port 后端端口
     * @return 已登记且健康返回 true，未登记的 backend 视为健康
     */
    NEFORCE_NODISCARD bool is_healthy(const string& host, ports port) const;
};

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_LOAD_BALANCER_HPP__
