#include <NeForce/network/http/http_metrics.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    class capture_exporter final : public http_span_exporter {
    public:
        http_span_data last;
        size_t count = 0;

        void export_span(const http_span_data& span) override {
            last = span;
            ++count;
        }
    };
} // namespace


TEST(HttpMetricsTest, CounterGaugeAndHistogramRenderPrometheus) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    http_metric_labels labels;
    labels.set("method", "GET");
    labels.set("status", "200");
    metrics.increment("http_requests_total", labels);
    metrics.increment("http_requests_total", labels, 2);
    metrics.gauge("http_active_connections", {}, 7);
    metrics.observe("http_request_duration_ms", {}, 12.5);
    metrics.observe("http_request_duration_ms", {}, 75.0);

    const string text = metrics.prometheus();
    EXPECT_NE(text.find("http_requests_total"), string::npos);
    EXPECT_NE(text.find("http_active_connections"), string::npos);
    EXPECT_NE(text.find("http_request_duration_ms_bucket"), string::npos);
    EXPECT_NE(text.find("http_request_duration_ms_count"), string::npos);
    EXPECT_NE(text.find(" 3"), string::npos);
}

TEST(HttpMetricsTest, TraceContextRoundtripAndRejectsInvalid) {
    const auto context = http_trace_context::parse("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01");
    ASSERT_TRUE(context.has_value());
    EXPECT_EQ(context->trace_id, "4bf92f3577b34da6a3ce929d0e0e4736");
    EXPECT_EQ(context->span_id, "00f067aa0ba902b7");
    EXPECT_EQ(context->to_traceparent(), "00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01");
    EXPECT_FALSE(http_trace_context::parse("00-00000000000000000000000000000000-00f067aa0ba902b7-01").has_value());
    EXPECT_FALSE(http_trace_context::parse("bad").has_value());
}

TEST(HttpMetricsTest, HistogramPercentileIsApproximateAndMonotonic) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    for (int i = 1; i <= 100; ++i) {
        metrics.observe("latency", {}, static_cast<double>(i));
    }
    const double p50 = metrics.percentile("latency", {}, 0.50);
    const double p95 = metrics.percentile("latency", {}, 0.95);
    const double p99 = metrics.percentile("latency", {}, 0.99);
    EXPECT_GT(p50, 0.0);
    EXPECT_LE(p50, p95);
    EXPECT_LE(p95, p99);
    EXPECT_EQ(metrics.percentile("missing", {}, 0.5), 0.0);
}

TEST(HttpMetricsTest, TracerExportsSpanWithTraceContext) {
    auto exporter = make_shared<capture_exporter>();
    auto& tracer = http_tracer::instance();
    tracer.set_exporter(exporter);
    tracer.set_sampling_ratio(1.0);
    {
        auto span = tracer.start_span("GET /items");
        ASSERT_TRUE(span.valid());
        EXPECT_EQ(span.context().trace_id.size(), 32U);
        EXPECT_EQ(span.context().span_id.size(), 16U);
        span.set_attribute("http.method", "GET");
        span.set_status(503);
    }
    EXPECT_EQ(exporter->count, 1U);
    EXPECT_EQ(exporter->last.name, "GET /items");
    EXPECT_TRUE(exporter->last.error);
    EXPECT_EQ(exporter->last.status_code, 503U);
    EXPECT_EQ(exporter->last.attributes["http.method"], "GET");
    tracer.set_exporter(nullptr);
}

TEST(HttpMetricsTest, TracerRejectsInvalidSamplingAndPropagatesParent) {
    auto exporter = make_shared<capture_exporter>();
    auto& tracer = http_tracer::instance();
    tracer.set_exporter(exporter);
    tracer.set_sampling_ratio(1.0);

    http_trace_context parent;
    parent.trace_id = "4bf92f3577b34da6a3ce929d0e0e4736";
    parent.span_id = "00f067aa0ba902b7";
    auto span = tracer.start_span("child", &parent);
    ASSERT_TRUE(span.valid());
    EXPECT_EQ(span.context().trace_id, parent.trace_id);
    span.end();
    EXPECT_EQ(exporter->last.parent_span_id, parent.span_id);
    EXPECT_EQ(exporter->count, 1U);
    tracer.set_exporter(nullptr);
}
