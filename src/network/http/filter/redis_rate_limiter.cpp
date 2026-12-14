#include <NeForce/network/http/filter/redis_rate_limiter.hpp>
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

vector<string> redis_rate_limiter_filter::build_eval_args(const string_view key, const string_view window_ms) {
    return {"EVAL", lua_script(), "1", string(key.data(), key.size()), string(window_ms)};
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
        const string client_ip(request.client_ip());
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

bool redis_rate_limiter_filter::consume_redis(const string& key, int64_t& current, int64_t& ttl_ms) {
    lock<mutex> lk(mutex_);
    if (!transport_) {
        return false;
    }
    if (!transport_->connected()) {
        string error;
        if (!transport_->connect(error)) {
            return false;
        }
    }
    const string window_text = to_string(options_.window.count());
    const redis_reply reply = transport_->execute(build_eval_args(key.view(), window_text.view()));
    if (reply.type != redis_reply_type::array || reply.element_count() < 2) {
        return false;
    }
    if (reply.element(0).type != redis_reply_type::integer_value ||
        reply.element(1).type != redis_reply_type::integer_value) {
        return false;
    }
    current = reply.element(0).number;
    ttl_ms = reply.element(1).number;
    return true;
}

void redis_rate_limiter_filter::apply_headers(http_response& response, const uint64_t limit, const uint64_t remaining,
                                              const uint64_t reset_seconds) const {
    if (!options_.emit_rate_limit_headers) {
        return;
    }
    response.set_header("X-RateLimit-Limit", to_string(limit));
    response.set_header("X-RateLimit-Remaining", to_string(remaining));
    response.set_header("X-RateLimit-Reset", to_string(reset_seconds));
}

bool redis_rate_limiter_filter::apply_fallback(const string& key, http_response& response) {
    token_bucket_limiter::rate_limit_state state;
    const bool allowed = fallback_.allow(key, options_.fallback_rate, options_.fallback_burst, &state);
    ++fallback_count_;
    if (options_.emit_fallback_header) {
        response.set_header("X-RateLimit-Fallback", "1");
    }
    if (!allowed) {
        const uint64_t retry_after = state.retry_after_seconds > 0 ? state.retry_after_seconds : 1;
        response.status = http_status::too_many_requests;
        response.status_message = "Too Many Requests";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Rate limit exceeded. Please try again later.";
        response.set_header(http_key::Retry_After(), to_string(retry_after));
        apply_headers(response, static_cast<uint64_t>(state.limit), 0, retry_after);
        return false;
    }
    apply_headers(response, static_cast<uint64_t>(state.limit), static_cast<uint64_t>(state.remaining),
                  state.retry_after_seconds);
    return true;
}

bool redis_rate_limiter_filter::pre_filter(http_request& request, http_response& response) {
    const string key = build_key(request);

    int64_t current = 0;
    int64_t ttl_ms = 0;
    if (!consume_redis(key, current, ttl_ms)) {
        return apply_fallback(key, response);
    }

    const uint64_t limit = options_.limit;
    const uint64_t consumed = current < 0 ? 0 : static_cast<uint64_t>(current);
    const uint64_t remaining = consumed >= limit ? 0 : limit - consumed;
    const uint64_t reset_seconds = ttl_ms > 0 ? (static_cast<uint64_t>(ttl_ms) + 999U) / 1000U : 1U;

    if (consumed > limit) {
        response.status = http_status::too_many_requests;
        response.status_message = "Too Many Requests";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Rate limit exceeded. Please try again later.";
        response.set_header(http_key::Retry_After(), to_string(reset_seconds));
        apply_headers(response, limit, 0, reset_seconds);
        return false;
    }

    apply_headers(response, limit, remaining, reset_seconds);
    return true;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
