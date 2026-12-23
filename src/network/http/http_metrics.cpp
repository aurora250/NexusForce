#include <NeForce/network/http/http_metrics.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/utility/packages.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    string escape_label(const string& value) {
        string output;
        for (const char c: value) {
            if (c == '\\' || c == '"' || c == '\n') {
                output.push_back('\\');
            }
            output.push_back(c);
        }
        return output;
    }

    bool is_hex(const string_view value) {
        if (value.empty()) {
            return false;
        }
        for (const char c: value) {
            if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) {
                return false;
            }
        }
        return true;
    }

    string hex64(uint64_t value) {
        static constexpr char digits[] = "0123456789abcdef";
        string output(16, '0');
        for (int index = 15; index >= 0; --index) {
            output[static_cast<size_t>(index)] = digits[value & 0x0FU];
            value >>= 4;
        }
        return output;
    }

    bool sampled(const double ratio) noexcept {
        if (ratio >= 1.0) {
            return true;
        }
        if (ratio <= 0.0) {
            return false;
        }
        return secret::next_float<double>() < ratio;
    }
} // namespace


void http_metric_labels::set(const string& name, const string& value) { values[name] = value; }

string http_metric_labels::to_string() const {
    vector<string> parts;
    parts.reserve(values.size());
    for (const auto& item: values) {
        parts.push_back(item.first + "=\"" + escape_label(item.second) + "\"");
    }
    string output;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) {
            output += ",";
        }
        output += parts[i];
    }
    return output;
}

http_metrics& http_metrics::instance() {
    static http_metrics metrics;
    return metrics;
}

http_metrics::series& http_metrics::series_for(const string& name, const http_metric_labels& labels, const bool gauge,
                                               const bool histogram) {
    const string label_text = labels.to_string();
    const string key = name + "{" + label_text + "}";
    auto it = series_.find(key);
    if (it == series_.end()) {
        // Hard cap on distinct time series; overflow is folded into an untagged per-process series.
        constexpr size_t max_series = 2048;
        if (series_.size() >= max_series) {
            if (overflow_series_.data.bounds.empty()) {
                overflow_series_.data.bounds = {1, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000};
                overflow_series_.data.buckets.assign(overflow_series_.data.bounds.size() + 1, 0);
            }
            overflow_series_.name = name;
            overflow_series_.labels = label_text;
            overflow_series_.is_gauge = gauge;
            overflow_series_.is_histogram = histogram;
            return overflow_series_;
        }
        series value;
        value.name = name;
        value.labels = label_text;
        value.is_gauge = gauge;
        value.is_histogram = histogram;
        if (histogram) {
            value.data.bounds = {1, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000};
            value.data.buckets.assign(value.data.bounds.size() + 1, 0);
        }
        series_[key] = move(value);
        it = series_.find(key);
    }
    return it->second;
}

void http_metrics::increment(const string& name, const http_metric_labels& labels, const uint64_t delta) {
    lock<mutex> lk(mutex_);
    series_for(name, labels, false, false).value += delta;
}

void http_metrics::gauge(const string& name, const http_metric_labels& labels, const int64_t value) {
    lock<mutex> lk(mutex_);
    series_for(name, labels, true, false).value = static_cast<uint64_t>(value);
}

void http_metrics::observe(const string& name, const http_metric_labels& labels, const double value) {
    lock<mutex> lk(mutex_);
    series& item = series_for(name, labels, false, true);
    item.data.count += 1;
    item.data.sum += value;
    for (size_t i = 0; i < item.data.bounds.size(); ++i) {
        if (value <= item.data.bounds[i]) {
            item.data.buckets[i] += 1;
        }
    }
    item.data.buckets.back() += 1;
}

double http_metrics::percentile(const string& name, const http_metric_labels& labels, const double quantile) const {
    lock<mutex> lk(mutex_);
    const string key = name + "{" + labels.to_string() + "}";
    const auto it = series_.find(key);
    if (it == series_.end() || !it->second.is_histogram || it->second.data.count == 0) {
        return 0.0;
    }
    const auto& data = it->second.data;
    const double target = (quantile <= 0.0 ? 0.0 : (quantile > 1.0 ? 1.0 : quantile)) * static_cast<double>(data.count);
    double lower_bound = 0.0;
    uint64_t previous_count = 0;
    for (size_t index = 0; index < data.bounds.size(); ++index) {
        const uint64_t cumulative = data.buckets[index];
        const double upper_bound = data.bounds[index];
        if (static_cast<double>(cumulative) >= target) {
            if (cumulative == previous_count) {
                return upper_bound;
            }
            const double fraction =
                    (target - static_cast<double>(previous_count)) / static_cast<double>(cumulative - previous_count);
            return lower_bound + (upper_bound - lower_bound) * fraction;
        }
        previous_count = cumulative;
        lower_bound = upper_bound;
    }
    return data.bounds.empty() ? 0.0 : data.bounds.back();
}

string http_metrics::prometheus() const {
    lock<mutex> lk(mutex_);
    string output;
    for (const auto& entry: series_) {
        const series& item = entry.second;
        if (item.is_histogram) {
            output += "# TYPE ";
            output += item.name;
            output += " histogram\n";
            for (size_t i = 0; i < item.data.bounds.size(); ++i) {
                output += item.name;
                output += "_bucket{";
                if (!item.labels.empty()) {
                    output += item.labels;
                    output += ",";
                }
                output += "le=\"";
                output += to_string(item.data.bounds[i]);
                output += "\"} ";
                output += to_string(item.data.buckets[i]);
                output += "\n";
            }
            output += item.name;
            output += "_bucket{";
            if (!item.labels.empty()) {
                output += item.labels;
                output += ",";
            }
            output += "le=\"+Inf\"} ";
            output += to_string(item.data.buckets.back());
            output += "\n";
            output += item.name;
            output += "_sum{";
            output += item.labels;
            output += "} ";
            output += to_string(item.data.sum);
            output += "\n";
            output += item.name;
            output += "_count{";
            output += item.labels;
            output += "} ";
            output += to_string(item.data.count).data();
            output += "\n";
        } else {
            output += "# TYPE ";
            output += item.name;
            output += item.is_gauge ? " gauge\n" : " counter\n";
            output += item.name;
            if (!item.labels.empty()) {
                output += "{";
                output += item.labels;
                output += "}";
            }
            output += " ";
            output += to_string(item.value).data();
            output += "\n";
        }
    }
    return output;
}

void http_metrics::reset() {
    lock<mutex> lk(mutex_);
    series_.clear();
}

optional<http_trace_context> http_trace_context::parse(const string_view value) {
    if (value.size() != 55 || value[2] != '-' || value[35] != '-' || value[52] != '-') {
        return none;
    }
    if (!value.starts_with("00")) {
        return none;
    }
    const string_view trace = value.substr(3, 32);
    const string_view span = value.substr(36, 16);
    const string_view flags = value.substr(53, 2);
    if (!is_hex(trace) || !is_hex(span) || !is_hex(flags)) {
        return none;
    }
    if (trace == "00000000000000000000000000000000" || span == "0000000000000000") {
        return none;
    }
    http_trace_context context;
    context.trace_id = trace;
    context.span_id = span;
    context.flags = static_cast<uint8_t>(to_uint32(flags, nullptr, 16));
    return context;
}

string http_trace_context::to_traceparent() const { return "00-" + trace_id + "-" + span_id + "-01"; }

struct http_span::state {
    http_span_data data;
    http_trace_context context;
    shared_ptr<http_span_exporter> exporter;
    bool ended = false;
};

http_span::~http_span() { end(); }

http_span::http_span(http_span&& other) noexcept :
state_(move(other.state_)) {
    other.state_.reset();
}

http_span& http_span::operator=(http_span&& other) noexcept {
    if (this != &other) {
        end();
        state_ = move(other.state_);
        other.state_.reset();
    }
    return *this;
}

void http_span::set_attribute(const string& key, const string& value) {
    if (state_ != nullptr) {
        state_->data.attributes[key] = value;
    }
}

void http_span::set_attribute(const string& key, const int64_t value) {
    set_attribute(key, string(to_string(value).data()));
}

void http_span::set_status(const uint16_t code) {
    if (state_ == nullptr) {
        return;
    }
    state_->data.status_code = code;
    if (code >= 500) {
        state_->data.error = true;
    }
}

void http_span::record_error(const string_view message) {
    if (state_ != nullptr) {
        state_->data.error = true;
        state_->data.attributes["error.message"] = string(message.data(), message.size());
    }
}

void http_span::end() noexcept {
    if (state_ == nullptr || state_->ended) {
        return;
    }
    state_->ended = true;
    state_->data.duration = time_cast<milliseconds>(steady_clock::now() - state_->data.start_time);
    if (state_->exporter != nullptr) {
        try {
            state_->exporter->export_span(state_->data);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // A failing exporter must never break request handling.
        }
    }
}

const http_trace_context& http_span::context() const noexcept {
    static const http_trace_context empty;
    return state_ == nullptr ? empty : state_->context;
}

bool http_span::valid() const noexcept { return state_ != nullptr; }

http_tracer& http_tracer::instance() {
    static http_tracer tracer;
    return tracer;
}

void http_tracer::set_exporter(shared_ptr<http_span_exporter> exporter) {
    lock<mutex> lk(mutex_);
    exporter_ = move(exporter);
}

void http_tracer::set_sampling_ratio(const double ratio) noexcept {
    lock<mutex> lk(mutex_);
    sampling_ratio_ = ratio < 0.0 ? 0.0 : (ratio > 1.0 ? 1.0 : ratio);
}

http_span http_tracer::start_span(string name, const http_trace_context* parent) {
    shared_ptr<http_span_exporter> exporter;
    double ratio = 1.0;
    {
        lock<mutex> lk(mutex_);
        exporter = exporter_;
        ratio = sampling_ratio_;
    }
    http_span span;
    if (!sampled(ratio)) {
        return span;
    }
    span.state_ = make_shared<http_span::state>();
    span.state_->exporter = move(exporter);
    span.state_->data.name = move(name);
    span.state_->data.start_time = steady_clock::now();
    if (parent != nullptr && !parent->trace_id.empty()) {
        span.state_->data.trace_id = parent->trace_id;
        span.state_->data.parent_span_id = parent->span_id;
    } else {
        span.state_->data.trace_id = make_trace_id();
    }
    span.state_->data.span_id = make_span_id();
    span.state_->context.trace_id = span.state_->data.trace_id;
    span.state_->context.span_id = span.state_->data.span_id;
    span.state_->context.flags = 1;
    return span;
}

string http_tracer::make_trace_id() { return hex64(secret::next_uint64()) + hex64(secret::next_uint64()); }

string http_tracer::make_span_id() { return hex64(secret::next_uint64()); }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
