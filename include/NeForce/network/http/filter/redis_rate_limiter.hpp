#ifndef NEFORCE_NETWORK_HTTP_REDIS_RATE_LIMITER_HPP__
#define NEFORCE_NETWORK_HTTP_REDIS_RATE_LIMITER_HPP__

/**
 * @file redis_rate_limiter.hpp
 * @brief 基于 Redis Lua 的分布式限流过滤器
 */

#include "NeForce/network/http/filter/rate_limiter.hpp"
#include "NeForce/network/http/session_store_redis.hpp"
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
 * @class redis_rate_limiter_filter
 * @brief Redis 分布式限流过滤器
 *
 * 使用 Redis Lua 脚本原子执行 `INCR` + `PEXPIRE` 实现固定窗口计数，key 由前缀、路由和用户/IP 组成。
 * Redis 不可用或响应非法时退化为每实例独立令牌桶并放宽分布式限额，生产集群建议显式设置 `fail_closed`。
 */
struct NEFORCE_API redis_rate_limit_options {
    /**
     * @brief Redis 不可用时的失败策略
     */
    enum class failure_policy : uint8_t {
        fallback_local, ///< 回退到进程内令牌桶
        fail_open,      ///< 放行并记录回退头
        fail_closed     ///< 返回 429 拒绝
    };

    uint64_t limit{60};                                        ///< 固定窗口内允许的请求数
    milliseconds window{60000};                                ///< 固定窗口长度
    double fallback_rate{10.0};                                ///< 回退令牌桶每秒补充速率
    double fallback_burst{20.0};                               ///< 回退令牌桶容量
    bool per_route{false};                                     ///< 是否按路由独立限流
    bool emit_rate_limit_headers{true};                        ///< 是否下发 X-RateLimit-* 头
    bool emit_fallback_header{true};                           ///< 回退时是否下发 `X-RateLimit-Fallback`
    string key_prefix{"ratelimit:"};                           ///< Redis key 前缀
    size_t max_redirects{3};                                   ///< Redis Cluster MOVED/ASK 最大重定向次数
    size_t trusted_proxy_hops{1};                              ///< trust_forwarded_headers 为真时，右侧可信代理跳数
    redis_transport_factory transport_factory;                 ///< 重定向节点传输工厂，空表示使用 redis_make_transport
    failure_policy on_failure{failure_policy::fallback_local}; ///< Redis 失败策略
    milliseconds slow_io_warning_threshold{500};               ///< Redis 连接/执行超过该耗时输出一次告警，<=0 关闭
    bool warn_on_fallback{true};                               ///< 首次回退本地桶时输出告警

    /**
     * @brief 每用户维度 key 钩子
     *
     * 返回非空字符串时使用 `user:<返回值>` 作为身份，否则使用客户端 IP。
     */
    function<string(const http_request&)> user_key_resolver;
};


/**
 * @class redis_rate_limiter_filter
 * @brief Redis 分布式限流过滤器
 *
 * 使用 Redis Lua 脚本原子执行 `INCR` + `PEXPIRE` 实现固定窗口计数，key 由前缀、路由和用户/IP 组成。
 *
 * @note 当前为单连接串行执行，高并发/低延迟场景应注入带超时的 transport 或连接池支持
 */
class NEFORCE_API redis_rate_limiter_filter final : public http_filter {
private:
    mutable mutex mutex_;
    shared_ptr<redis_transport> transport_;
    redis_rate_limit_options options_;
    token_bucket_limiter fallback_;
    atomic<uint64_t> fallback_count_{0};
    mutable atomic<bool> fallback_warned_{false};
    mutable atomic<bool> slow_io_warned_{false};

public:
    /**
     * @brief 使用已有传输构造
     * @param transport Redis 传输，为空时回退本地
     * @param options 限流选项
     */
    explicit redis_rate_limiter_filter(shared_ptr<redis_transport> transport, redis_rate_limit_options options = {});

    /**
     * @brief 使用节点地址构造
     * @param endpoint Redis 节点
     * @param options 限流选项
     * @note 未启用 hiredis 时将回退本地令牌桶
     */
    explicit redis_rate_limiter_filter(redis_endpoint endpoint, redis_rate_limit_options options = {});

    /**
     * @brief 设置 Redis 传输
     * @param transport 新传输，可为空
     */
    void set_transport(shared_ptr<redis_transport> transport);

    /**
     * @brief 获取回退本地令牌桶的累计次数
     */
    NEFORCE_NODISCARD uint64_t fallback_count() const noexcept { return fallback_count_.load(); }

    /**
     * @brief 获取 Lua 脚本
     */
    NEFORCE_NODISCARD static string lua_script();

    /**
     * @brief 构造 EVAL 参数
     * @param key 限流 key
     * @param window_ms 窗口毫秒数
     * @return `{"EVAL", script, "1", key, window_ms}`
     */
    NEFORCE_NODISCARD static vector<string> build_eval_args(string_view key, string_view window_ms);

    /**
     * @brief 根据请求生成限流 key
     * @param request HTTP 请求
     * @return Redis key
     */
    NEFORCE_NODISCARD string build_key(const http_request& request) const;

    bool pre_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& /*request*/, http_response& /*response*/) override {}
    NEFORCE_NODISCARD string name() const override { return "redis_rate_limiter_filter"; }

private:
    NEFORCE_NODISCARD bool consume_redis(const string& key, int64_t& current, int64_t& ttl_ms);
    NEFORCE_NODISCARD shared_ptr<redis_transport> make_redirect_transport(const redis_endpoint& endpoint,
                                                                          const redis_endpoint& current) const;
    bool apply_fallback(const string& key, http_response& response);
    bool apply_failure_policy(const string& key, http_response& response);
    void apply_headers(http_response& response, uint64_t limit, uint64_t remaining, uint64_t reset_seconds) const;
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_REDIS_RATE_LIMITER_HPP__
