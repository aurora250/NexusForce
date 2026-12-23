#ifndef NEFORCE_NETWORK_HTTP_RATE_LIMITER_HPP__
#define NEFORCE_NETWORK_HTTP_RATE_LIMITER_HPP__

/**
 * @file rate_limiter.hpp
 * @brief 令牌桶限流器
 *
 * 基于令牌桶算法的HTTP请求限流过滤器。支持：
 * - 每IP / 每用户 / 每路由独立限流桶
 * - 可配置填充速率和突发容量
 * - LRU淘汰过期桶
 * - 可选 X-RateLimit-* 响应头
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/time/clocks.hpp"
#include "NeForce/network/http/filter/http_filter.hpp"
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
 * @struct token_bucket
 * @brief 令牌桶数据结构
 */
struct NEFORCE_API token_bucket {
    double tokens{0.};           ///< 当前令牌数
    milliseconds last_refill{0}; ///< 上次补充时间
    double refill_rate{1.};      ///< 每秒补充令牌数
    double capacity{1.};         ///< 桶容量
    mutable mutex mutex_;        ///< 保护内部状态

    token_bucket() = default;
    ~token_bucket() = default;

    token_bucket(double rate, double burst);
    token_bucket(const token_bucket& other);

    token_bucket& operator=(const token_bucket& other);

    /**
     * @brief 尝试消耗一个令牌
     * @param now 当前时间
     * @param remaining 消耗后的剩余令牌数
     * @param retry_after_ms 距离下一次可用令牌的毫秒数
     * @return 消耗成功返回true
     */
    bool try_consume(milliseconds now, double* remaining = nullptr, uint64_t* retry_after_ms = nullptr);

    /**
     * @brief 补充令牌
     * @param now 当前时间
     */
    void refill(milliseconds now);
};

/**
 * @class token_bucket_limiter
 * @brief 令牌桶限流管理器
 *
 * 管理多个客户端/路由的令牌桶，支持LRU淘汰和批量清理。
 */
class NEFORCE_API token_bucket_limiter {
public:
    /**
     * @struct rate_limit_state
     * @brief 单次限流检查结果
     */
    struct rate_limit_state {
        double limit{0.};                ///< 桶容量
        double remaining{0.};            ///< 当前剩余令牌数
        uint64_t retry_after_seconds{0}; ///< 距离下一次可用令牌/桶重置的秒数
    };

private:
    struct bucket_entry {
        token_bucket bucket;
        milliseconds last_access;
    };

    double default_rate_{10.0};
    double default_burst_{20.0};

    mutable mutex mutex_;
    flat_unordered_map<string, bucket_entry> buckets_;

public:
    token_bucket_limiter() = default;

    /**
     * @brief 检查并消耗令牌
     * @param key 客户端标识
     * @param rate 每秒补充令牌数（<=0 使用默认）
     * @param burst 桶容量（<=0 使用默认）
     * @param state 本次检查的限流状态
     * @return 允许通过返回true，被限制返回false
     */
    bool allow(const string& key, double rate = 0.0, double burst = 0.0, rate_limit_state* state = nullptr);

    /**
     * @brief 设置默认的令牌补充速率
     * @param rate 默认的令牌补充速率
     */
    void set_default_rate(double rate);

    /**
     * @brief 设置默认的桶容量
     * @param burst 默认的桶容量
     */
    void set_default_burst(double burst);

    /**
     * @brief 获取桶数量
     */
    NEFORCE_NODISCARD size_t size() const;

    /**
     * @brief 清理过期的桶
     * @param max_age 超过此时间未使用的桶将被移除
     */
    void cleanup_expired(seconds max_age = seconds{300});
};


/**
 * @class token_bucket_filter
 * @brief 令牌桶HTTP限流过滤器
 *
 * 在pre_filter阶段基于客户端IP和路由进行限流。
 * 默认配置：每秒10请求，突发20请求，每IP独立限流。
 */
class NEFORCE_API token_bucket_filter final : public http_filter {
private:
    token_bucket_limiter limiter_;

public:
    double default_rate{10.0};           ///< 默认每秒请求数
    double default_burst{20.0};          ///< 默认突发容量
    bool per_route{false};               ///< 是否对每个路由单独限流
    bool enabled{true};                  ///< 是否启用
    bool emit_rate_limit_headers{false}; ///< 是否下发 X-RateLimit-* 响应头
    size_t trusted_proxy_hops{1};        ///< trust_forwarded_headers 为真时，右侧可信代理跳数，1 表示取 XFF 最右项

    /**
     * @brief 每用户维度 key 钩子
     *
     * 返回非空字符串时使用 `user:<返回值>` 作为限流key，返回空则回退到IP。
     */
    function<string(const http_request&)> user_key_resolver;

public:
    token_bucket_filter() = default;

    explicit token_bucket_filter(double rate, double burst) :
    default_rate(rate),
    default_burst(burst) {}

    bool pre_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& request, http_response& response) override {}

    void cleanup_expired(seconds max_age = seconds{300});

    NEFORCE_NODISCARD string name() const override { return "token_bucket_filter"; }
};

/**
 * @brief 计算限流使用的客户端地址
 * @param request HTTP 请求
 * @param trusted_proxy_hops 可信代理跳数，仅在 request.trust_forwarded_headers 为真时读取 XFF 并从右向左跳过
 * @return 客户端地址，无法确定时返回空字符串
 */
NEFORCE_NODISCARD NEFORCE_API string rate_limit_client_ip(const http_request& request, size_t trusted_proxy_hops);

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_RATE_LIMITER_HPP__
