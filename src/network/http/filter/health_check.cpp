#include <NeForce/core/async/future/future.hpp>
#include <NeForce/core/async/future/promise.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/filter/health_check.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    int64_t current_time_ms() { return static_cast<int64_t>(steady_clock::now().since_epoch().count() / 1'000'000); }

    string json_escape(const string_view input) {
        string escaped;
        escaped.reserve(input.size());
        for (const char c: input) {
            if (c == '"' || c == '\\') {
                escaped += '\\';
            }
            escaped += c;
        }
        return escaped;
    }
} // namespace


health_check_filter::health_check_filter() { start_time_ms_ = current_time_ms(); }

void health_check_filter::add_check(const string& name, check_callback check, const milliseconds timeout) {
    lock<mutex> lk(mutex_);
    checks_[name] = check_entry{move(check), timeout};
}

void health_check_filter::remove_check(const string& name) {
    lock<mutex> lk(mutex_);
    checks_.erase(name);
}

bool health_check_filter::run_check(const check_callback& check, const milliseconds timeout) const {
    if (!check) {
        return true;
    }
    if (timeout.count() <= 0) {
        try {
            return check();
        } catch (...) {
            return false;
        }
    }

    // Run the user callback on a worker and bound the wait,
    // so a stuck dependency cannot block the health endpoint indefinitely.
    auto promise_ptr = make_shared<promise<bool>>();
    auto future_result = promise_ptr->get_future();
    const check_callback& callback = check;
    try {
        thread([promise_ptr, callback]() {
            try {
                promise_ptr->set_value(callback ? callback() : true);
            } catch (...) {
                try {
                    promise_ptr->set_value(false);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // ignore
                }
            }
        }).detach();
    } catch (...) {
        // Thread creation failure: degrade to the synchronous check.
        try {
            return check();
        } catch (...) {
            return false;
        }
    }

    if (future_result.wait_for(milliseconds(timeout.count())) != future_status::ready) {
        return false;
    }
    try {
        return future_result.get();
    } catch (...) {
        return false;
    }
}

vector<pair<string, bool>> health_check_filter::run_checks() const {
    vector<pair<string, check_entry>> snapshot;
    {
        lock<mutex> lk(mutex_);
        snapshot.reserve(checks_.size());
        for (const auto& kv: checks_) {
            snapshot.emplace_back(kv.first, kv.second);
        }
    }

    vector<pair<string, bool>> results;
    results.reserve(snapshot.size());
    for (const auto& item: snapshot) {
        const milliseconds timeout = item.second.timeout.count() > 0 ? item.second.timeout : check_timeout_;
        results.emplace_back(item.first, run_check(item.second.check, timeout));
    }
    return results;
}

pair<string, bool> health_check_filter::build_health_json(const vector<pair<string, bool>>& results) const {
    bool all_ok = true;
    for (const auto& result: results) {
        if (!result.second) {
            all_ok = false;
            break;
        }
    }

    const int64_t now_ms = current_time_ms();
    const int64_t uptime_s = (now_ms - start_time_ms_.load()) / 1000;

    // TODO: using json_builder instead
    string json = R"({"status":")";
    json += all_ok ? "ok" : "unhealthy";
    json += R"(","uptime":)";
    json += to_string(uptime_s);

    if (!results.empty()) {
        json += R"(,"checks":{)";
        bool first = true;
        for (const auto& result: results) {
            if (!first) {
                json += ",";
            }
            first = false;
            json += "\"" + json_escape(result.first.view()) + "\":\"" + (result.second ? "ok" : "fail") + "\"";
        }
        json += "}";
    }

    json += "}";
    return {json, all_ok};
}

bool health_check_filter::pre_filter(http_request& request, http_response& response) {
    if (!enabled) {
        return true;
    }
    if (request.path != path) {
        return true;
    }

    if (!request.method.is_get() && !request.method.is_head()) {
        response.status = http_status::method_not_allowed;
        response.status_message = "Method Not Allowed";
        response.set_header("Allow", "GET, HEAD");
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Method Not Allowed";
        return false;
    }

    const auto results = run_checks();
    bool all_healthy = true;
    for (const auto& result: results) {
        if (!result.second) {
            all_healthy = false;
            break;
        }
    }

    if (show_details) {
        auto health = build_health_json(results);
        response.body = move(health.first);
        all_healthy = health.second;
    } else {
        response.body = all_healthy ? R"({"status":"ok"})" : R"({"status":"unhealthy"})";
    }

    response.set_content_type(http_content::JSON_APP());
    response.status = all_healthy ? http_status::ok : http_status::service_unavailable;
    response.status_message = all_healthy ? "OK" : "Service Unavailable";
    response.headers["Cache-Control"] = "no-cache, no-store, must-revalidate";
    return false;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
