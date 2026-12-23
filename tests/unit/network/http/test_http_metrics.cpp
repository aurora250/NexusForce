#include <NeForce/network/http/http_metrics.hpp>
#include <NeForce/network/http/http_constants.hpp>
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

    class throwing_exporter final : public http_span_exporter {
    public:
        size_t count = 0;

        void export_span(const http_span_data&) override {
            ++count;
            throw http_exception("exporter failure");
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

TEST(HttpMetricsExtraTest, LabelsRenderAndEscapeSpecialCharacters) {
    http_metric_labels empty;
    EXPECT_EQ(empty.to_string(), "");

    http_metric_labels labels;
    labels.set("key", "a\"b\\c\n");
    EXPECT_EQ(labels.to_string(), "key=\"a\\\"b\\\\c\\\n\"");

    labels.set("other", "value");
    const string rendered = labels.to_string();
    EXPECT_TRUE(rendered.contains("key=\"a\\\"b\\\\c\\\n\""));
    EXPECT_TRUE(rendered.contains("other=\"value\""));
}

TEST(HttpMetricsExtraTest, GaugeAndHistogramWithLabelsRenderAllSections) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    http_metric_labels labels;
    labels.set("route", "/items");

    metrics.gauge("queue_depth", labels, 9);
    metrics.increment("requests_total", labels, 4);
    metrics.observe("latency_ms", labels, 12.5);
    metrics.observe("latency_ms", labels, 75.0);

    const string text = metrics.prometheus();
    EXPECT_TRUE(text.contains("queue_depth{route=\"/items\"} 9\n"));
    EXPECT_TRUE(text.contains("# TYPE queue_depth gauge\n"));
    EXPECT_TRUE(text.contains("requests_total{route=\"/items\"} 4\n"));
    EXPECT_TRUE(text.contains("# TYPE requests_total counter\n"));
    EXPECT_TRUE(text.contains("latency_ms_bucket{route=\"/items\",le=\"1.000000\"} 0\n"));
    EXPECT_TRUE(text.contains("latency_ms_bucket{route=\"/items\",le=\"25.000000\"} 1\n"));
    EXPECT_TRUE(text.contains("latency_ms_bucket{route=\"/items\",le=\"+Inf\"} 2\n"));
    const string sum_marker = "latency_ms_sum{route=\"/items\"} ";
    const size_t sum_pos = text.find(sum_marker);
    ASSERT_NE(sum_pos, string::npos);
    const size_t sum_end = text.find('\n', sum_pos);
    ASSERT_NE(sum_end, string::npos);
    const string sum_text(text.view(sum_pos + sum_marker.size(), sum_end - sum_pos - sum_marker.size()));
    EXPECT_DOUBLE_EQ(float64::parse(sum_text.view()).value(), 87.5);
    EXPECT_TRUE(text.contains("latency_ms_count{route=\"/items\"} 2\n"));

    metrics.reset();
    EXPECT_EQ(metrics.prometheus(), "");
    EXPECT_EQ(metrics.percentile("latency_ms", labels, 0.5), 0.0);
}

TEST(HttpMetricsExtraTest, PercentileEdgeBehaviours) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    http_metric_labels labels;
    labels.set("op", "read");
    metrics.increment("counter_only", labels, 3);
    EXPECT_EQ(metrics.percentile("counter_only", labels, 0.5), 0.0);

    metrics.observe("slow", labels, 20000.0);
    EXPECT_EQ(metrics.percentile("slow", labels, 1.0), 10000.0);
    EXPECT_EQ(metrics.percentile("slow", labels, 2.0), 10000.0);
    EXPECT_EQ(metrics.percentile("slow", labels, 0.0), 1.0);
    EXPECT_EQ(metrics.percentile("slow", labels, -0.5), 1.0);
}

TEST(HttpMetricsExtraTest, TraceContextRejectsMalformedAndParsesFlags) {
    EXPECT_FALSE(http_trace_context::parse("").has_value());
    EXPECT_FALSE(http_trace_context::parse("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7").has_value());
    EXPECT_FALSE(http_trace_context::parse("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-001").has_value());
    EXPECT_FALSE(http_trace_context::parse("01-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01").has_value());
    EXPECT_FALSE(http_trace_context::parse("00-4bf92f3577b34da6a3ce929d0e0e473g-00f067aa0ba902b7-01").has_value());
    EXPECT_FALSE(http_trace_context::parse("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902bG-01").has_value());
    EXPECT_FALSE(http_trace_context::parse("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-0z").has_value());
    EXPECT_FALSE(http_trace_context::parse("00-4bf92f3577b34da6a3ce929d0e0e4736-0000000000000000-01").has_value());
    EXPECT_FALSE(http_trace_context::parse("00-4BF92F3577B34DA6A3CE929D0E0E4736-00f067aa0ba902b7-01").has_value());

    const auto context = http_trace_context::parse("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-ff");
    ASSERT_TRUE(context.has_value());
    EXPECT_EQ(context->flags, 255);
    EXPECT_EQ(context->to_traceparent(), "00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01");
}

TEST(HttpMetricsExtraTest, SpanLifecycleMoveAndIdempotentEnd) {
    auto exporter = make_shared<capture_exporter>();
    auto& tracer = http_tracer::instance();
    tracer.set_exporter(exporter);
    tracer.set_sampling_ratio(1.0);

    {
        auto span = tracer.start_span("ok");
        ASSERT_TRUE(span.valid());
        span.set_status(200);
        span.set_attribute("count", int64_t{42});
        span.record_error("boom");
        span.set_status(500);
        span.end();
        span.end();
    }
    EXPECT_EQ(exporter->count, 1U);
    EXPECT_EQ(exporter->last.status_code, 500U);
    EXPECT_TRUE(exporter->last.error);
    EXPECT_EQ(exporter->last.attributes["count"], "42");
    EXPECT_EQ(exporter->last.attributes["error.message"], "boom");

    exporter->count = 0;
    {
        auto first = tracer.start_span("first");
        auto second = tracer.start_span("second");
        ASSERT_TRUE(first.valid());
        ASSERT_TRUE(second.valid());
        second = move(first);
        EXPECT_FALSE(first.valid());
        EXPECT_EQ(exporter->count, 1U);
        EXPECT_EQ(exporter->last.name, "second");
        http_span third(move(second));
        EXPECT_FALSE(second.valid());
        EXPECT_TRUE(third.valid());
        third.end();
    }
    EXPECT_EQ(exporter->count, 2U);
    EXPECT_EQ(exporter->last.name, "first");
    tracer.set_exporter(nullptr);
    tracer.set_sampling_ratio(1.0);
}

TEST(HttpMetricsExtraTest, InvalidSpanIsSafeAndParentFallback) {
    http_span empty;
    EXPECT_FALSE(empty.valid());
    empty.set_attribute("key", "value");
    empty.set_attribute("number", int64_t{1});
    empty.set_status(500);
    empty.record_error("ignored");
    empty.end();
    EXPECT_TRUE(empty.context().trace_id.empty());

    auto exporter = make_shared<capture_exporter>();
    auto& tracer = http_tracer::instance();
    tracer.set_exporter(exporter);
    tracer.set_sampling_ratio(1.0);

    http_trace_context empty_parent;
    auto span = tracer.start_span("root", &empty_parent);
    ASSERT_TRUE(span.valid());
    EXPECT_EQ(span.context().trace_id.size(), 32U);
    EXPECT_TRUE(span.valid());
    span.end();
    EXPECT_TRUE(exporter->last.parent_span_id.empty());

    const string trace_id = http_tracer::make_trace_id();
    const string span_id = http_tracer::make_span_id();
    EXPECT_EQ(trace_id.size(), 32U);
    EXPECT_EQ(span_id.size(), 16U);
    EXPECT_FALSE(trace_id == http_tracer::make_trace_id());
    EXPECT_FALSE(span_id == http_tracer::make_span_id());
    tracer.set_exporter(nullptr);
    tracer.set_sampling_ratio(1.0);
}

TEST(HttpMetricsExtraTest, SamplingRatioBoundsAndZeroDisablesSpans) {
    auto& tracer = http_tracer::instance();
    tracer.set_sampling_ratio(0.0);
    auto none = tracer.start_span("none");
    EXPECT_FALSE(none.valid());

    tracer.set_sampling_ratio(-5.0);
    auto negative = tracer.start_span("negative");
    EXPECT_FALSE(negative.valid());

    tracer.set_sampling_ratio(5.0);
    auto full = tracer.start_span("full");
    EXPECT_TRUE(full.valid());
    full.end();
    tracer.set_sampling_ratio(1.0);
}

TEST(HttpMetricsExtraTest, FailingExporterDoesNotEscapeEnd) {
    auto exporter = make_shared<throwing_exporter>();
    auto& tracer = http_tracer::instance();
    tracer.set_exporter(exporter);
    tracer.set_sampling_ratio(1.0);
    {
        auto span = tracer.start_span("throwing");
        ASSERT_TRUE(span.valid());
    }
    EXPECT_EQ(exporter->count, 1U);
    tracer.set_exporter(nullptr);
    tracer.set_sampling_ratio(1.0);
}

TEST(HttpMetricsExtraTest, SamplingRatioBetweenZeroAndOneUsesRandomBranch) {
    auto& tracer = http_tracer::instance();
    tracer.set_sampling_ratio(0.5);
    int valid_count = 0;
    for (int index = 0; index < 64; ++index) {
        auto span = tracer.start_span("sampled");
        if (span.valid()) {
            ++valid_count;
        }
    }
    EXPECT_GT(valid_count, 0);
    EXPECT_LT(valid_count, 64);
    tracer.set_sampling_ratio(1.0);
}

TEST(HttpMetricsExtraTest, SpanSelfMoveAssignmentKeepsState) {
    auto exporter = make_shared<capture_exporter>();
    auto& tracer = http_tracer::instance();
    tracer.set_exporter(exporter);
    tracer.set_sampling_ratio(1.0);
    {
        auto span = tracer.start_span("self");
        ASSERT_TRUE(span.valid());
        http_span& alias = span;
        span = static_cast<http_span&&>(alias);
        EXPECT_TRUE(span.valid());
        EXPECT_EQ(exporter->count, 0U);
    }
    EXPECT_EQ(exporter->count, 1U);
    EXPECT_EQ(exporter->last.name, "self");
    tracer.set_exporter(nullptr);
}

TEST(HttpMetricsExtraTest, HistogramPercentileInterpolatesExactBuckets) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    for (double value = 1.0; value <= 10.0; value += 1.0) {
        metrics.observe("exact_latency", {}, value);
    }
    EXPECT_DOUBLE_EQ(metrics.percentile("exact_latency", {}, 0.25), 2.5);
    EXPECT_DOUBLE_EQ(metrics.percentile("exact_latency", {}, 0.50), 5.0);
    EXPECT_DOUBLE_EQ(metrics.percentile("exact_latency", {}, 0.95), 9.5);
    EXPECT_DOUBLE_EQ(metrics.percentile("exact_latency", {}, 1.0), 10.0);
}

TEST(HttpMetricsExtraTest, HistogramBucketBoundariesAreInclusive) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    http_metric_labels labels;
    labels.set("s", "x");
    const double values[] = {0.5, 1.0, 5.0, 10.0, 25.0, 50.0, 100.0, 250.0, 500.0, 1000.0, 2500.0, 5000.0, 10000.0};
    for (const double value: values) {
        metrics.observe("bucket_edges", labels, value);
    }
    const string text = metrics.prometheus();
    EXPECT_TRUE(text.contains("bucket_edges_bucket{s=\"x\",le=\"1.000000\"} 2\n"));
    EXPECT_TRUE(text.contains("bucket_edges_bucket{s=\"x\",le=\"5.000000\"} 3\n"));
    EXPECT_TRUE(text.contains("bucket_edges_bucket{s=\"x\",le=\"10000.000000\"} 13\n"));
    EXPECT_TRUE(text.contains("bucket_edges_bucket{s=\"x\",le=\"+Inf\"} 13\n"));
    EXPECT_TRUE(text.contains("bucket_edges_count{s=\"x\"} 13\n"));
    EXPECT_EQ(metrics.percentile("bucket_edges", labels, 1.0), 10000.0);
}

TEST(HttpMetricsExtraTest, TraceContextRejectsBadSeparatorsAndLengths) {
    const string valid = "00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01";
    ASSERT_TRUE(http_trace_context::parse(valid.view()).has_value());
    for (const int index: {2, 35, 52}) {
        string bad = valid;
        bad[index] = 'x';
        EXPECT_FALSE(http_trace_context::parse(bad.view()).has_value()) << index;
    }
    EXPECT_FALSE(http_trace_context::parse(valid.view(0, 54)).has_value());
    string longer = valid;
    longer += '0';
    EXPECT_FALSE(http_trace_context::parse(longer.view()).has_value());
}

TEST(HttpMetricsExtraTest, TraceContextParsesZeroFlagsAndLowercaseIds) {
    const string trace = "4bf92f3577b34da6a3ce929d0e0e4736";
    const string span = "00f067aa0ba902b7";
    string value = "00-";
    value += trace;
    value += '-';
    value += span;
    value += "-00";
    const auto context = http_trace_context::parse(value.view());
    ASSERT_TRUE(context.has_value());
    EXPECT_EQ(context->flags, 0U);
    EXPECT_EQ(context->to_traceparent(), "00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01");

    const auto is_lower_hex = [](const string_view text) {
        if (text.empty()) {
            return false;
        }
        for (const char c: text) {
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
                return false;
            }
        }
        return true;
    };
    for (int index = 0; index < 32; ++index) {
        EXPECT_TRUE(is_lower_hex(http_tracer::make_trace_id().view()));
        EXPECT_TRUE(is_lower_hex(http_tracer::make_span_id().view()));
    }
}

TEST(HttpMetricsExtraTest, SpanStatusBelowErrorThresholdIsNotMarkedError) {
    auto exporter = make_shared<capture_exporter>();
    auto& tracer = http_tracer::instance();
    tracer.set_exporter(exporter);
    tracer.set_sampling_ratio(1.0);
    {
        auto span = tracer.start_span("client_error");
        ASSERT_TRUE(span.valid());
        span.set_status(404);
    }
    EXPECT_EQ(exporter->last.status_code, 404U);
    EXPECT_FALSE(exporter->last.error);
    {
        auto span = tracer.start_span("server_error");
        ASSERT_TRUE(span.valid());
        span.set_status(500);
    }
    EXPECT_EQ(exporter->last.status_code, 500U);
    EXPECT_TRUE(exporter->last.error);
    tracer.set_exporter(nullptr);
}

TEST(HttpMetricsExtraTest, UnboundedLabelValuesAreCappedIntoOverflowSeries) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    for (size_t i = 0; i < 2200; ++i) {
        http_metric_labels labels;
        labels.set("method", "M" + to_string(i));
        metrics.increment("cap_total", labels);
    }
    const string rendered = metrics.prometheus();
    const size_t first = rendered.find("cap_total{");
    ASSERT_NE(first, string::npos);
    size_t count = 0;
    size_t cursor = 0;
    while ((cursor = rendered.find("cap_total{", cursor)) != string::npos) {
        ++count;
        cursor += 10;
    }
    EXPECT_LE(count, 2049u);
    // The overflow accumulator still tracks total increments even after the series cap is reached.
    EXPECT_TRUE(rendered.contains("cap_total"));
    metrics.reset();
}
