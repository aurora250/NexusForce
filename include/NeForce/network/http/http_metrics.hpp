#ifndef NEFORCE_NETWORK_HTTP_HTTP_METRICS_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_METRICS_HPP__

/**
 * @file http_metrics.hpp
 * @brief HTTP 运行时指标、Prometheus 暴露与 W3C TraceContext
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/string/string.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/time/clocks.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @struct http_metric_labels
 * @brief 指标标签集合
 */
struct NEFORCE_API http_metric_labels {
    flat_unordered_map<string, string> values; ///< 标签键值

    void set(const string& name, const string& value);
    NEFORCE_NODISCARD string to_string() const;
};

/**
 * @class http_metrics
 * @brief 进程内 HTTP 指标注册表
 */
class NEFORCE_API http_metrics {
public:
    static http_metrics& instance();

    /**
     * @brief 增加计数器
     * @param name 指标名
     * @param labels 标签
     * @param delta 增量
     */
    void increment(const string& name, const http_metric_labels& labels = {}, uint64_t delta = 1);

    /**
     * @brief 设置 gauge
     * @param name 指标名
     * @param labels 标签
     * @param value 当前值
     */
    void gauge(const string& name, const http_metric_labels& labels, int64_t value);

    /**
     * @brief 记录直方图观测值
     * @param name 指标名
     * @param labels 标签
     * @param value 毫秒观测值
     */
    void observe(const string& name, const http_metric_labels& labels, double value);

    /**
     * @brief 估算指定分位数
     * @param name 指标名
     * @param labels 标签
     * @param quantile 分位数，取值 (0, 1]
     * @return 毫秒估算值，指标不存在返回 0
     */
    NEFORCE_NODISCARD double percentile(const string& name, const http_metric_labels& labels, double quantile) const;

    /**
     * @brief 渲染 Prometheus 文本格式
     * @return Prometheus exposition
     */
    NEFORCE_NODISCARD string prometheus() const;

    /**
     * @brief 清空所有指标
     */
    void reset();

private:
    struct histogram {
        vector<double> bounds;
        vector<uint64_t> buckets;
        uint64_t count = 0;
        double sum = 0;
    };
    struct series {
        string name;
        string labels;
        uint64_t value = 0;
        bool is_gauge = false;
        bool is_histogram = false;
        histogram data;
    };
    mutable mutex mutex_;
    flat_unordered_map<string, series> series_;

    series& series_for(const string& name, const http_metric_labels& labels, bool gauge, bool histogram);
};

/**
 * @struct http_trace_context
 * @brief W3C TraceContext
 */
struct NEFORCE_API http_trace_context {
    string trace_id;   ///< 32 位十六进制
    string span_id;    ///< 16 位十六进制
    uint8_t flags = 1; ///< trace flags

    /**
     * @brief 解析 traceparent
     * @param value traceparent 头
     * @return 合法返回上下文
     */
    NEFORCE_NODISCARD static optional<http_trace_context> parse(string_view value);

    /**
     * @brief 生成 traceparent
     * @return traceparent 头
     */
    NEFORCE_NODISCARD string to_traceparent() const;
};

/**
 * @struct http_span_data
 * @brief 导出的 span 数据
 */
struct NEFORCE_API http_span_data {
    string name;                                   ///< span 名称
    string trace_id;                               ///< 32 位十六进制 trace id
    string span_id;                                ///< 16 位十六进制 span id
    string parent_span_id;                         ///< 父 span id，可为空
    steady_clock::time_point start_time;           ///< 开始时刻
    milliseconds duration{0};                      ///< 持续时长
    flat_unordered_map<string, string> attributes; ///< 属性
    uint16_t status_code = 0;                      ///< HTTP 状态码，0 表示未设置
    bool error = false;                            ///< 是否标记为错误
};

/**
 * @class http_span_exporter
 * @brief span 导出接口
 *
 * 接入 OpenTelemetry 时实现该接口并在后端完成 batch/export。
 */
class NEFORCE_API http_span_exporter {
public:
    virtual ~http_span_exporter() = default;

    /**
     * @brief 导出一个已结束的 span
     * @param span span 数据
     */
    virtual void export_span(const http_span_data& span) = 0;
};

/**
 * @class http_span
 */
class NEFORCE_API http_span {
public:
    http_span() = default;
    ~http_span();

    http_span(const http_span&) = delete;
    http_span& operator=(const http_span&) = delete;
    http_span(http_span&& other) noexcept;
    http_span& operator=(http_span&& other) noexcept;

    /**
     * @brief 设置字符串属性
     * @param key 属性名
     * @param value 属性值
     */
    void set_attribute(const string& key, const string& value);

    /**
     * @brief 设置数值属性
     * @param key 属性名
     * @param value 属性值
     */
    void set_attribute(const string& key, int64_t value);

    /**
     * @brief 记录 HTTP 状态码，5xx 自动标记为错误
     * @param code 状态码
     */
    void set_status(uint16_t code);

    /**
     * @brief 标记错误
     * @param message 错误信息
     */
    void record_error(string_view message);

    /**
     * @brief 结束并导出 span
     */
    void end() noexcept;

    NEFORCE_NODISCARD const http_trace_context& context() const noexcept;
    NEFORCE_NODISCARD bool valid() const noexcept;

private:
    friend class http_tracer;

    struct state;
    shared_ptr<state> state_;
};

/**
 * @class http_tracer
 * @brief 进程内 tracer
 */
class NEFORCE_API http_tracer {
public:
    static http_tracer& instance();

    /**
     * @brief 设置导出器
     * @param exporter 导出器，空指针表示停止导出
     */
    void set_exporter(shared_ptr<http_span_exporter> exporter);

    /**
     * @brief 设置采样率
     * @param ratio 采样率，取值 [0, 1]
     */
    void set_sampling_ratio(double ratio) noexcept;

    /**
     * @brief 开始一个 span
     * @param name span 名称
     * @param parent 父上下文，空表示新建 trace
     * @return span 对象
     */
    NEFORCE_NODISCARD http_span start_span(string name, const http_trace_context* parent = nullptr);

    /**
     * @brief 生成新的 trace id
     * @return 32 位小写十六进制
     */
    NEFORCE_NODISCARD static string make_trace_id();

    /**
     * @brief 生成新的 span id
     * @return 16 位小写十六进制
     */
    NEFORCE_NODISCARD static string make_span_id();

private:
    http_tracer() = default;

    mutable mutex mutex_;
    shared_ptr<http_span_exporter> exporter_;
    double sampling_ratio_{1.0};
};

/**
 * @defgroup HTTPMetricsNames 标准指标名
 * @{
 */

NEFORCE_INLINE17 constexpr string_view http_metric_server_requests = "http_server_requests_total"; ///< 服务端请求计数

NEFORCE_INLINE17 constexpr string_view http_metric_server_duration =
        "http_server_request_duration_milliseconds";                                                 ///< 服务端请求耗时

NEFORCE_INLINE17 constexpr string_view http_metric_server_active = "http_server_active_connections"; ///< 服务端活跃连接

NEFORCE_INLINE17 constexpr string_view http_metric_server_tls_handshake =
        "http_server_tls_handshake_milliseconds"; ///< 服务端 TLS 握手耗时

NEFORCE_INLINE17 constexpr string_view http_metric_client_requests = "http_client_requests_total"; ///< 客户端请求计数

NEFORCE_INLINE17 constexpr string_view http_metric_client_duration =
        "http_client_request_duration_milliseconds"; ///< 客户端请求耗时

NEFORCE_INLINE17 constexpr string_view http_metric_client_connect =
        "http_client_connect_milliseconds"; ///< 客户端连接耗时

/** @} */

/** @} */ // HTTP

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
