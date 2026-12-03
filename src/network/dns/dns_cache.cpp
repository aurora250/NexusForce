#include <NeForce/core/exception/exception.hpp>
#include <NeForce/network/dns/dns_cache.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    // Entries older than their effective TTL are stale.
    // The caller-supplied TTL is capped by max_ttl so a malicious or buggy upstream cannot pin an entry forever.
    seconds effective_ttl(seconds ttl, seconds max_ttl) noexcept {
        if (max_ttl > seconds{0} && ttl > max_ttl) {
            return max_ttl;
        }
        return ttl;
    }

    void validate_config(const dns_cache_config& config) {
        if (config.capacity.is_zero()) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_cache capacity must be positive"));
        }
        if (config.max_ttl < seconds{0}) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_cache max_ttl must not be negative"));
        }
        if (config.serve_stale < seconds{0}) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_cache serve_stale must not be negative"));
        }
        if (config.prefetch_threshold < seconds{0}) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_cache prefetch_threshold must not be negative"));
        }
    }
} // namespace


dns_cache::dns_cache(dns_cache_config config) :
config_(config),
cache_(config.capacity.bytes()) {
    validate_config(config_);
}

void dns_cache::put(const string& key, const dns_query_result& result, seconds ttl, const string& ecs_scope) {
    if (ttl < seconds{0}) {
        NEFORCE_THROW_EXCEPTION(value_exception("dns_cache ttl must not be negative"));
    }

    lock<mutex> guard(mutex_);
    if (!config_.enabled) {
        return;
    }

    const seconds stored_ttl = effective_ttl(ttl, config_.max_ttl);

    // lru_cache evicts internally without reporting the victim;
    // a new key inserted at full capacity always triggers exactly one eviction, so it can be counted here.
    if (!cache_.contains(key) && cache_.size() >= config_.capacity.bytes()) {
        ++stats_.evictions;
    }

    entry value;
    value.result = result;
    value.inserted_at = steady_clock::now();
    value.ttl = stored_ttl;
    value.ecs_scope = ecs_scope;
    cache_.put(key, value);
    ++stats_.inserts;
}

optional<dns_query_result> dns_cache::get(const string& key, const bool allow_stale, bool* stale) {
    if (stale != nullptr) {
        *stale = false;
    }

    lock<mutex> guard(mutex_);
    if (!config_.enabled) {
        ++stats_.misses;
        return none;
    }

    const auto cached = cache_.get(key);
    if (!cached) {
        ++stats_.misses;
        return none;
    }

    const auto now = steady_clock::now();
    const auto expiry = cached->inserted_at + cached->ttl;
    if (now < expiry) {
        ++stats_.hits;
        if (config_.prefetch_threshold > seconds{0} && expiry - now < config_.prefetch_threshold) {
            ++stats_.prefetch_requests;
        }
        return optional<dns_query_result>{cached->result};
    }

    const auto stale_deadline = expiry + config_.serve_stale;
    if (allow_stale && config_.serve_stale > seconds{0} && now < stale_deadline) {
        ++stats_.stale_hits;
        // Serving stale data is itself a request to refresh the entry.
        ++stats_.prefetch_requests;
        if (stale != nullptr) {
            *stale = true;
        }
        return optional<dns_query_result>{cached->result};
    }

    // Drop the entry once it can no longer be served, stale window included.
    if (now >= stale_deadline) {
        cache_.erase(key);
    }
    ++stats_.misses;
    return none;
}

bool dns_cache::invalidate(const string& key) {
    lock<mutex> guard(mutex_);
    if (!cache_.erase(key)) {
        return false;
    }
    ++stats_.invalidations;
    return true;
}

void dns_cache::clear() noexcept {
    lock<mutex> guard(mutex_);
    cache_.clear();
}

size_t dns_cache::size() const noexcept {
    lock<mutex> guard(mutex_);
    return cache_.size();
}

byte_size dns_cache::capacity() const noexcept { return config_.capacity; }

dns_cache_stats dns_cache::stats() const noexcept {
    lock<mutex> guard(mutex_);
    return stats_;
}

vector<string> dns_cache::keys_needing_prefetch() const {
    lock<mutex> guard(mutex_);
    vector<string> keys;
    if (!config_.enabled) {
        return keys;
    }
    const auto now = steady_clock::now();
    const seconds threshold = config_.prefetch_threshold;
    const seconds stale_window = config_.serve_stale;

    // lru_cache exposes no key iteration; remove_if visits every entry and the
    // predicate always returns false, so this is a pure scan that preserves order.
    cache_.remove_if([&](const auto& pair) {
        const entry& value = pair.second;
        const auto expiry = value.inserted_at + value.ttl;
        bool needs_prefetch = false;
        if (now < expiry) {
            needs_prefetch = threshold > seconds{0} && expiry - now < threshold;
        } else {
            needs_prefetch = stale_window > seconds{0} && now < expiry + stale_window;
        }
        if (needs_prefetch) {
            keys.push_back(pair.first);
        }
        return false;
    });
    return keys;
}

bool dns_cache::needs_prefetch(const string& key) const {
    lock<mutex> guard(mutex_);
    if (!config_.enabled) {
        return false;
    }
    const auto cached = cache_.peek(key);
    if (!cached) {
        return false;
    }
    const auto now = steady_clock::now();
    const auto expiry = cached->inserted_at + cached->ttl;
    if (now < expiry) {
        return config_.prefetch_threshold > seconds{0} && expiry - now < config_.prefetch_threshold;
    }
    return config_.serve_stale > seconds{0} && now < expiry + config_.serve_stale;
}

optional<string> dns_cache::ecs_scope(const string& key) const {
    lock<mutex> guard(mutex_);
    const auto cached = cache_.peek(key);
    if (!cached) {
        return none;
    }
    return optional<string>{cached->ecs_scope};
}

string dns_cache::make_key(const string_view key, const string_view ecs_scope) {
    string composite(key);
    if (!ecs_scope.empty()) {
        composite.push_back('|');
        composite.append(ecs_scope.data(), ecs_scope.size());
    }
    return composite;
}

bool dns_cache::enabled() const noexcept {
    lock<mutex> guard(mutex_);
    return config_.enabled;
}

void dns_cache::set_enabled(const bool enable) noexcept {
    lock<mutex> guard(mutex_);
    config_.enabled = enable;
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
