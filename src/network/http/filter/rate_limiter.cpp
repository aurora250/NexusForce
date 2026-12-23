#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/filter/rate_limiter.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    milliseconds current_time_ms() { return time_cast<milliseconds>(steady_clock::now().since_epoch()); }

    uint64_t milliseconds_ceil(const double seconds) {
        if (seconds <= 0.0) {
            return 0;
        }
        const double value = seconds * 1000.0;
        return static_cast<uint64_t>(value) + (static_cast<double>(static_cast<uint64_t>(value)) < value ? 1U : 0U);
    }
} // namespace


string rate_limit_client_ip(const http_request& request, const size_t trusted_proxy_hops) {
    if (request.trust_forwarded_headers) {
        const string_view xff = request.header("X-Forwarded-For");
        if (!xff.empty()) {
            vector<string> hops;
            size_t start = 0;
            while (start <= xff.size()) {
                size_t comma = xff.find(',', start);
                if (comma == string_view::npos) {
                    comma = xff.size();
                }
                string hop(xff.view(start, comma - start));
                hop.trim();
                if (!hop.empty()) {
                    hops.push_back(move(hop));
                }
                if (comma >= xff.size()) {
                    break;
                }
                start = comma + 1;
            }
            if (!hops.empty()) {
                const size_t skip = trusted_proxy_hops > 0 ? trusted_proxy_hops - 1 : 0;
                const size_t index = hops.size() > skip ? hops.size() - 1 - skip : 0;
                return hops[index];
            }
        }
        const string_view xri = request.header("X-Real-IP");
        if (!xri.empty()) {
            return string(xri);
        }
    }
    return string(request.client_ip());
}

token_bucket::token_bucket(double rate, double burst) :
tokens(burst),
last_refill(current_time_ms()),
refill_rate(rate),
capacity(burst) {}

token_bucket::token_bucket(const token_bucket& other) :
tokens(other.tokens),
last_refill(other.last_refill),
refill_rate(other.refill_rate),
capacity(other.capacity) {}

token_bucket& token_bucket::operator=(const token_bucket& other) {
    if (this != &other) {
        tokens = other.tokens;
        last_refill = other.last_refill;
        refill_rate = other.refill_rate;
        capacity = other.capacity;
    }
    return *this;
}

bool token_bucket::try_consume(const milliseconds now, double* remaining, uint64_t* retry_after_ms) {
    lock<mutex> lk(mutex_);
    refill(now);

    const bool allowed = tokens >= 1.0;
    if (allowed) {
        tokens = tokens - 1.0;
    }

    if (remaining != nullptr) {
        *remaining = tokens;
    }
    if (retry_after_ms != nullptr) {
        const double rate = refill_rate > 0.0 ? refill_rate : 1.0;
        if (allowed) {
            // Time until the bucket is full again (used as X-RateLimit-Reset).
            const double until_full = (capacity - tokens) / rate;
            *retry_after_ms = milliseconds_ceil(until_full);
        } else {
            // Time until the next single token becomes available.
            const double until_next = (1.0 - tokens) / rate;
            *retry_after_ms = milliseconds_ceil(until_next);
            if (*retry_after_ms == 0) {
                *retry_after_ms = 1;
            }
        }
    }

    return allowed;
}

void token_bucket::refill(const milliseconds now) {
    if (now <= last_refill) {
        return;
    }

    const double elapsed = static_cast<double>(now.count() - last_refill.count()) / 1000.0;
    const double new_tokens = elapsed * refill_rate;

    if (new_tokens < 0.001) {
        return;
    }

    tokens = (tokens + new_tokens > capacity) ? capacity : tokens + new_tokens;
    last_refill = now;
}

void token_bucket_limiter::set_default_rate(const double rate) {
    lock<mutex> lk(mutex_);
    default_rate_ = rate;
}

void token_bucket_limiter::set_default_burst(const double burst) {
    lock<mutex> lk(mutex_);
    default_burst_ = burst;
}

size_t token_bucket_limiter::size() const {
    lock<mutex> lk(mutex_);
    return buckets_.size();
}

bool token_bucket_limiter::allow(const string& key, double rate, double burst, rate_limit_state* state) {
    static constexpr size_t max_buckets_count{10000};

    const milliseconds now = current_time_ms();

    lock<mutex> lk(mutex_);
    auto it = buckets_.find(key);
    if (it == buckets_.end()) {
        if (buckets_.size() >= max_buckets_count) {
            auto lru = buckets_.begin();
            for (auto bucket = buckets_.begin(); bucket != buckets_.end(); ++bucket) {
                if (bucket->second.last_access < lru->second.last_access) {
                    lru = bucket;
                }
            }
            buckets_.erase(lru);
        }

        const double r = (rate > 0.0) ? rate : default_rate_;
        const double b = (burst > 0.0) ? burst : default_burst_;
        auto& entry = buckets_[key];
        entry.bucket = token_bucket(r, b);
        entry.last_access = now;
        it = buckets_.find(key);
    }

    it->second.last_access = now;

    double remaining = 0.0;
    uint64_t retry_ms = 0;
    const bool allowed = it->second.bucket.try_consume(now, state != nullptr ? &remaining : nullptr,
                                                       state != nullptr ? &retry_ms : nullptr);

    if (state != nullptr) {
        state->limit = it->second.bucket.capacity;
        state->remaining = remaining;
        state->retry_after_seconds = (retry_ms + 999U) / 1000U;
    }

    return allowed;
}

void token_bucket_limiter::cleanup_expired(const seconds max_age) {
    const milliseconds now = current_time_ms();
    const auto threshold = time_cast<milliseconds>(max_age);

    lock<mutex> lk(mutex_);
    for (auto it = buckets_.begin(); it != buckets_.end();) {
        if (now - it->second.last_access >= threshold) {
            it = buckets_.erase(it);
        } else {
            ++it;
        }
    }
}

bool token_bucket_filter::pre_filter(http_request& request, http_response& response) {
    if (!enabled) {
        return true;
    }

    string key;
    if (user_key_resolver) {
        const string user_key = user_key_resolver(request);
        if (!user_key.empty()) {
            key = "user:" + user_key;
        }
    }
    if (key.empty()) {
        const string client_ip = rate_limit_client_ip(request, trusted_proxy_hops);
        // Fail closed: a request without an identified peer shares the "unknown" bucket
        // instead of bypassing rate limiting entirely.
        key = client_ip.empty() ? "unknown" : client_ip;
    }
    if (per_route) {
        key += ":" + request.path;
    }

    token_bucket_limiter::rate_limit_state state;
    if (!limiter_.allow(key, default_rate, default_burst, &state)) {
        response.status = http_status::too_many_requests;
        response.status_message = "Too Many Requests";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Rate limit exceeded. Please try again later.";
        // RFC 6585 §4: Retry-After reflects when a token becomes available.
        const uint64_t retry_after = state.retry_after_seconds > 0 ? state.retry_after_seconds : 1;
        response.set_header(http_key::Retry_After(), to_string(retry_after));
        if (emit_rate_limit_headers) {
            response.set_header("X-RateLimit-Limit", to_string(static_cast<uint64_t>(state.limit)));
            response.set_header("X-RateLimit-Remaining", "0");
            response.set_header("X-RateLimit-Reset", to_string(retry_after));
        }
        return false;
    }

    if (emit_rate_limit_headers) {
        response.set_header("X-RateLimit-Limit", to_string(static_cast<uint64_t>(state.limit)));
        response.set_header("X-RateLimit-Remaining", to_string(static_cast<uint64_t>(state.remaining)));
        response.set_header("X-RateLimit-Reset", to_string(state.retry_after_seconds));
    }

    return true;
}

void token_bucket_filter::cleanup_expired(const seconds max_age) { limiter_.cleanup_expired(max_age); }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
