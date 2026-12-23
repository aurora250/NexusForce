#ifndef NEFORCE_HTTP_REQUEST_OBSERVATION_HPP__
#define NEFORCE_HTTP_REQUEST_OBSERVATION_HPP__
#include <NeForce/network/http/http_metrics.hpp>
#include <NeForce/network/http/http_server_message.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__
NEFORCE_BEGIN_INNER__

inline string normalize_metric_method(const string_view method) {
    static constexpr string_view known[] = {"GET",     "HEAD",    "POST",  "PUT",  "DELETE",
                                            "CONNECT", "OPTIONS", "TRACE", "PATCH"};
    for (const auto standard: known) {
        if (method.size() == standard.size() && http_iequals(method, standard)) {
            return standard;
        }
    }
    return "OTHER";
}

class request_observation {
    steady_clock::time_point started_{steady_clock::now()};
    string method_;
    http_span span_;

public:
    explicit request_observation(const http_request& request) noexcept {
        try {
            method_ = normalize_metric_method(request.method.method().view());
            const auto traceparent = request.header("traceparent");
            if (!traceparent.empty()) {
                const auto parent = http_trace_context::parse(traceparent);
                if (parent) {
                    span_ = http_tracer::instance().start_span("HTTP " + method_, &*parent);
                    if (span_.valid()) {
                        span_.set_attribute("http.method", method_);
                        span_.set_attribute("http.target", request.path);
                    }
                }
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    }

    void finish(http_response& response) noexcept {
        const auto code = static_cast<uint16_t>(response.status);
        const auto status =
                !response.redirect_url.empty() && (code < 300 || code >= 400) ? http_status::found : response.status;
        try {
            http_metric_labels labels;
            labels.set("method", method_);
            labels.set("status", to_string(static_cast<uint16_t>(status)));
            auto& metrics = http_metrics::instance();
            metrics.increment(string(http_metric_server_requests), labels);
            const auto elapsed = time_cast<milliseconds>(steady_clock::now() - started_);
            metrics.observe(string(http_metric_server_duration), labels, static_cast<double>(elapsed.count()));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        if (span_.valid()) {
            try {
                span_.set_status(static_cast<uint16_t>(status));
                response.set_header("traceparent", span_.context().to_traceparent());
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
            span_.end();
        }
    }
};

NEFORCE_END_INNER__
NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
