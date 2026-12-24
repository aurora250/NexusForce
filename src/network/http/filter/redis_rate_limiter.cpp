#include <NeForce/network/http/filter/redis_rate_limiter.hpp>
#include <NeForce/core/system/console.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    const string script = "local current = redis.call('INCR', KEYS[1]) "
                          "local ttl = redis.call('PTTL', KEYS[1]) "
                          "if ttl < 0 then redis.call('PEXPIRE', KEYS[1], ARGV[1]); ttl = tonumber(ARGV[1]) end "
                          "return {current, ttl}";
}


redis_rate_limiter_filter::redis_rate_limiter_filter(shared_ptr<redis_transport> transport,
                                                     redis_rate_limit_options options) :
transport_(move(transport)),
options_(move(options)) {}

redis_rate_limiter_filter::redis_rate_limiter_filter(redis_endpoint endpoint, redis_rate_limit_options options) :
transport_(redis_make_transport(endpoint)),
options_(move(options)) {}

void redis_rate_limiter_filter::set_transport(shared_ptr<redis_transport> transport) {
    lock<mutex> lk(mutex_);
    transport_ = move(transport);
}

string redis_rate_limiter_filter::lua_script() { return script; }

vector<string> redis_rate_limiter_filter::build_eval_args(const string_view key, const string_view window) {
    return {"EVAL", lua_script(), "1", string(key.data(), key.size()), string(window)};
}

string redis_rate_limiter_filter::build_key(const http_request& request) const {
    string identity;
    if (options_.user_key_resolver) {
        const string user = options_.user_key_resolver(request);
        if (!user.empty()) {
            identity = "user:" + user;
        }
    }
    if (identity.empty()) {
        const string client_ip = rate_limit_client_ip(request, options_.trusted_proxy_hops);
        identity = client_ip.empty() ? "unknown" : client_ip;
    }

    string key = options_.key_prefix;
    if (options_.per_route) {
        key += request.path;
        key += ':';
    }
    key += identity;
    return key;
}

shared_ptr<redis_transport> redis_rate_limiter_filter::make_redirect_transport(const redis_endpoint& endpoint,
                                                                               const redis_endpoint& current) const {
    redis_endpoint target = endpoint;
    if (target.password.empty()) {
        target.password = current.password;
    }
    shared_ptr<redis_transport> transport;
    if (options_.transport_factory) {
        transport = options_.transport_factory(target);
    } else {
        transport = redis_make_transport(target);
    }
    if (!transport) {
        return {};
    }
    string error;
    if (!transport->connect(error)) {
        return {};
    }
    return transport;
}

bool redis_rate_limiter_filter::consume_redis(const string& key, int64_t& current, milliseconds& ttl) {
    // TODO: P2 move Redis EVAL and connection establishment out of this global mutex with a pooled client;
    // slow Redis currently serializes every request on this filter.
    lock<mutex> lk(mutex_);
    struct slow_io_guard {
        milliseconds started{0};
        milliseconds threshold{0};
        atomic<bool>* warned{nullptr};

        ~slow_io_guard() {
            try {
                if (warned == nullptr || threshold.count() <= 0) {
                    return;
                }
                const milliseconds elapsed = steady_clock::now_milliseconds() - started;
                if (elapsed >= threshold && !warned->load()) {
                    warned->store(true);
                    eprintfln("[WARN] redis_rate_limiter: Redis connect/EVAL exceeded {} ms (elapsed {} ms). "
                              "Check Redis latency/timeout or inject a transport with a shorter socket timeout.",
                              threshold.count(), elapsed.count());
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
        }
    };
    slow_io_guard io_guard;
    io_guard.started = steady_clock::now_milliseconds();
    io_guard.threshold = options_.slow_io_warning_threshold;
    io_guard.warned = &slow_io_warned_;
    if (!transport_) {
        return false;
    }
    const string window_text = to_string(options_.window.count());
    const vector<string> args = build_eval_args(key.view(), window_text.view());
    auto exec_transport = transport_;
    for (size_t attempt = 0; attempt <= options_.max_redirects; ++attempt) {
        if (!exec_transport) {
            return false;
        }
        if (!exec_transport->connected()) {
            string error;
            if (!exec_transport->connect(error)) {
                return false;
            }
        }
        redis_reply reply = exec_transport->execute(args);
        if (reply.is_transport_failure()) {
            exec_transport->disconnect();
            string error;
            if (!exec_transport->connect(error)) {
                return false;
            }
            reply = exec_transport->execute(args);
        }
        if (reply.type == redis_reply_type::array && reply.element_count() >= 2 &&
            reply.element(0).type == redis_reply_type::integer_value &&
            reply.element(1).type == redis_reply_type::integer_value) {
            current = reply.element(0).number;
            ttl = reply.element(1).number;
            return true;
        }
        if (!reply.is_error()) {
            return false;
        }
        auto redirect = redis_parse_redirect(reply.text.view());
        if (!redirect) {
            return false;
        }
        auto target = make_redirect_transport(redirect->endpoint, exec_transport->endpoint());
        if (!target) {
            return false;
        }
        if (redirect->ask) {
            target->execute({"ASKING"});
            reply = target->execute(args);
            if (reply.type == redis_reply_type::array && reply.element_count() >= 2 &&
                reply.element(0).type == redis_reply_type::integer_value &&
                reply.element(1).type == redis_reply_type::integer_value) {
                current = reply.element(0).number;
                ttl = reply.element(1).number;
                return true;
            }
            if (!reply.is_error()) {
                return false;
            }
            redirect = redis_parse_redirect(reply.text.view());
            if (!redirect) {
                return false;
            }
            target = make_redirect_transport(redirect->endpoint, target->endpoint());
            if (!target) {
                return false;
            }
            if (redirect->ask) {
                target->execute({"ASKING"});
                reply = target->execute(args);
                if (reply.type == redis_reply_type::array && reply.element_count() >= 2 &&
                    reply.element(0).type == redis_reply_type::integer_value &&
                    reply.element(1).type == redis_reply_type::integer_value) {
                    current = reply.element(0).number;
                    ttl = reply.element(1).number;
                    return true;
                }
                return false;
            }
        }
        transport_ = target;
        exec_transport = target;
    }
    return false;
}

void redis_rate_limiter_filter::apply_headers(http_response& response, const uint64_t limit, const uint64_t remaining,
                                              const seconds reset) const {
    if (!options_.emit_rate_limit_headers) {
        return;
    }
    response.set_header("X-RateLimit-Limit", to_string(limit));
    response.set_header("X-RateLimit-Remaining", to_string(remaining));
    response.set_header("X-RateLimit-Reset", to_string(reset.count()));
}

bool redis_rate_limiter_filter::apply_fallback(const string& key, http_response& response) {
    token_bucket_limiter::rate_limit_state state;
    const bool allowed = fallback_.allow(key, options_.fallback_rate, options_.fallback_burst, &state);
    ++fallback_count_;
    if (options_.emit_fallback_header) {
        response.set_header("X-RateLimit-Fallback", "1");
    }
    if (!allowed) {
        const seconds retry_after = state.retry_after.count() > 0 ? state.retry_after : 1;
        response.status = http_status::too_many_requests;
        response.status_message = "Too Many Requests";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Rate limit exceeded. Please try again later.";
        response.set_header(http_key::Retry_After(), to_string(retry_after.count()));
        apply_headers(response, static_cast<uint64_t>(state.limit), 0, retry_after);
        return false;
    }
    apply_headers(response, static_cast<uint64_t>(state.limit), static_cast<uint64_t>(state.remaining),
                  state.retry_after);
    return true;
}

bool redis_rate_limiter_filter::apply_failure_policy(const string& key, http_response& response) {
    // TODO: P2 make fail_closed the production default (or require an explicit fallback policy); fallback_local
    // silently relaxes distributed limits to per-instance buckets during Redis outages/Cluster routing failures.
    if (options_.on_failure == redis_rate_limit_options::failure_policy::fallback_local) {
        if (options_.warn_on_fallback && !fallback_warned_.load()) {
            fallback_warned_.store(true);
            eprintln("[WARN] redis_rate_limiter: Redis unavailable/invalid, falling back to a per-instance token "
                     "bucket. Distributed limits are NOT enforced; configure on_failure=fail_closed for strict "
                     "production enforcement.");
        }
        return apply_fallback(key, response);
    }
    if (options_.emit_fallback_header) {
        response.set_header("X-RateLimit-Fallback", "1");
    }
    if (options_.on_failure == redis_rate_limit_options::failure_policy::fail_open) {
        return true;
    }
    response.status = http_status::too_many_requests;
    response.status_message = "Too Many Requests";
    response.set_content_type(http_content::PLAIN_TEXT());
    response.body = "Rate limit backend unavailable. Please try again later.";
    response.set_header(http_key::Retry_After(), "1");
    return false;
}

bool redis_rate_limiter_filter::pre_filter(http_request& request, http_response& response) {
    const string key = build_key(request);

    int64_t current = 0;
    milliseconds ttl = 0;
    if (!consume_redis(key, current, ttl)) {
        return apply_failure_policy(key, response);
    }

    const uint64_t limit = options_.limit;
    const uint64_t consumed = current < 0 ? 0 : static_cast<uint64_t>(current);
    const uint64_t remaining = consumed >= limit ? 0 : limit - consumed;
    const seconds reset = ttl.count() > 0 ? time_cast<seconds>(ttl + milliseconds{999}) : 1;

    if (consumed > limit) {
        response.status = http_status::too_many_requests;
        response.status_message = "Too Many Requests";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Rate limit exceeded. Please try again later.";
        response.set_header(http_key::Retry_After(), to_string(reset.count()));
        apply_headers(response, limit, 0, reset);
        return false;
    }

    apply_headers(response, limit, remaining, reset);
    return true;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
