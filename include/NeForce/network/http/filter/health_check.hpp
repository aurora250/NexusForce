#ifndef NEFORCE_NETWORK_HTTP_HEALTH_CHECK_HPP__
#define NEFORCE_NETWORK_HTTP_HEALTH_CHECK_HPP__

/**
 * @file health_check.hpp
 * @brief 健康检查端点过滤器
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/sync/mutex.hpp"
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
 * @class health_check_filter
 * @brief 健康检查端点过滤器
 *
 * 拦截预配置路径的 GET/HEAD 请求，返回 JSON 格式的健康状态。支持自定义健康检查回调。
 *
 * 响应格式：
 * {"status":"ok","uptime":12345,"checks":{"db":"ok","redis":"ok"}}
 * 非健康状态返回 503。非 GET/HEAD 请求返回 405 并携带 `Allow: GET, HEAD`。
 */
class NEFORCE_API health_check_filter final : public http_filter {
public:
    string path{"/healthz"}; ///< 健康检查路径
    bool show_details{true}; ///< 是否展示详细检查结果
    bool enabled{true};      ///< 是否启用

    using check_callback = function<bool()>;

    health_check_filter();

    /**
     * @brief 注册一个健康检查组件的回调
     * @param name 组件名
     * @param check 返回true表示健康
     * @param timeout 检查超时，0 表示使用 set_check_timeout 的默认值
     */
    void add_check(const string& name, check_callback check, milliseconds timeout = milliseconds{0});

    /**
     * @brief 移除健康检查组件
     * @param name 组件名
     */
    void remove_check(const string& name);

    /**
     * @brief 设置依赖检查的默认超时
     * @param timeout 超时时间，0 表示不限制
     */
    void set_check_timeout(milliseconds timeout) { check_timeout_ = timeout; }

    bool pre_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& /*request*/, http_response& /*response*/) override {}
    NEFORCE_NODISCARD string name() const override { return "health_check_filter"; }

private:
    struct check_entry {
        check_callback check;
        milliseconds timeout{0};
    };

    flat_unordered_map<string, check_entry> checks_;
    mutable mutex mutex_;
    atomic<int64_t> start_time_ms_{0};
    milliseconds check_timeout_{0};

    NEFORCE_NODISCARD pair<string, bool> build_health_json(const vector<pair<string, bool>>& results) const;
    NEFORCE_NODISCARD bool run_check(const check_callback& check, milliseconds timeout) const;
    NEFORCE_NODISCARD vector<pair<string, bool>> run_checks() const;
};

// TODO: Metrics collection — request count, latency percentiles (p50/p95/p99), error rate, active connections gauge
// TODO: Prometheus exposition format — /metrics endpoint with Prometheus text format for scraping
// TODO: OpenTelemetry tracing — distributed trace context propagation (W3C TraceContext / B3), span export to OTLP/Jaeger/Zipkin
// TODO: Admin endpoints — /actuator/loggers (dynamic log level), /actuator/threaddump, /actuator/env

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HEALTH_CHECK_HPP__
