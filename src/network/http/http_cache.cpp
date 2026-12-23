#include <NeForce/network/http/http_cache.hpp>
#include <NeForce/network/http/filter/redis_cache.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/time/clocks.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    uint64_t current_time_ms() { return static_cast<uint64_t>(steady_clock::now().since_epoch().count() / 1'000'000); }

    string_view stored_header(const flat_unordered_map<string, string>& headers, const string& name) {
        for (const auto& entry: headers) {
            if (entry.first.compare_ignore_case(name.view()) == 0) {
                return entry.second.view();
            }
        }
        return "";
    }

    string cache_target(const http_request& request) {
        string target = request.path;
        if (!request.query.empty()) {
            target += "?" + request.query;
        }
        return target;
    }

    bool cache_request_is_https(const http_request& request) {
        if (request.secure_transport) {
            return true;
        }
        if (!request.trust_forwarded_headers) {
            return false;
        }
        return http_iequals(request.header("X-Forwarded-Proto"), "https");
    }

    string cache_key_for(const http_method& method, const http_request& request) {
        const string host(request.header(http_key::Host()));
        const string_view scheme = cache_request_is_https(request) ? string_view("https") : string_view("http");
        return response_cache::build_key(method, scheme, host.view(), cache_target(request).view());
    }

    // Lower-cases and trims a Vary field list, collapsing duplicate names.
    string normalize_vary_spec(const string_view vary) {
        string spec;
        size_t pos = 0;
        while (pos <= vary.size()) {
            size_t comma = vary.find(',', pos);
            if (comma == string_view::npos) {
                comma = vary.size();
            }
            string token(http_trim_ows(vary.view(pos, comma - pos)));
            token = token.lowercase();
            if (!token.empty()) {
                if (token == "*") {
                    return "*";
                }
                const string_view current = spec.view();
                if (!http_header_list_contains(current, token.view())) {
                    if (!spec.empty()) {
                        spec += ", ";
                    }
                    spec += token;
                }
            }
            if (comma >= vary.size()) {
                break;
            }
            pos = comma + 1;
        }
        return spec;
    }

    string variant_key(const string& base_key, const string_view spec, const http_request& request) {
        string key = base_key;
        key += '\x1f';
        size_t pos = 0;
        while (pos <= spec.size()) {
            size_t comma = spec.find(',', pos);
            if (comma == string_view::npos) {
                comma = spec.size();
            }
            const string_view name = http_trim_ows(spec.view(pos, comma - pos));
            if (!name.empty()) {
                key += name;
                key += '=';
                key += request.header(name);
                key += '\x1e';
            }
            if (comma >= spec.size()) {
                break;
            }
            pos = comma + 1;
        }
        return key;
    }

    // Returns the numeric value of a Cache-Control directive, or none when the directive is absent / malformed.
    optional<int64_t> cache_control_seconds(const string_view cache_control, const string_view directive) {
        const string lower = string(cache_control).lowercase();
        size_t pos = 0;
        while (pos <= lower.size()) {
            size_t comma = lower.find(',', pos);
            if (comma == string::npos) {
                comma = lower.size();
            }
            const string token(lower.view(pos, comma - pos));
            const string trimmed(http_trim_ows(token.view()));
            if (trimmed.starts_with(directive)) {
                if (trimmed.size() == directive.size()) {
                    return int64_t{0};
                }
                if (trimmed[directive.size()] == '=') {
                    size_t begin = directive.size() + 1;
                    if (begin < trimmed.size() && trimmed[begin] == '"') {
                        ++begin;
                    }
                    int64_t value = 0;
                    size_t digits = 0;
                    while (begin + digits < trimmed.size() && trimmed[begin + digits] >= '0' &&
                           trimmed[begin + digits] <= '9') {
                        value = value * 10 + static_cast<int64_t>(trimmed[begin + digits] - '0');
                        ++digits;
                    }
                    if (digits > 0) {
                        return value;
                    }
                }
            }
            if (comma == lower.size()) {
                break;
            }
            pos = comma + 1;
        }
        return none;
    }

    bool etag_list_matches(const string_view if_none_match, const string_view etag) {
        const string_view list = http_trim_ows(if_none_match);
        if (list == "*") {
            return true;
        }
        size_t pos = 0;
        while (pos <= list.size()) {
            size_t comma = list.find(',', pos);
            if (comma == string_view::npos) {
                comma = list.size();
            }
            string_view candidate = http_trim_ows(list.view(pos, comma - pos));
            if (candidate.starts_with("W/")) {
                candidate = candidate.tail(2);
            }
            string_view current = http_trim_ows(etag);
            if (current.starts_with("W/")) {
                current = current.tail(2);
            }
            if (candidate == current) {
                return true;
            }
            if (comma == list.size()) {
                break;
            }
            pos = comma + 1;
        }
        return false;
    }

    bool request_forces_revalidation(const http_request& request) {
        const string_view cc = request.header(http_key::Cache_Control());
        if (cc.empty()) {
            return false;
        }
        if (http_header_list_contains(cc, "no-store")) {
            return true;
        }
        if (http_header_list_contains(cc, "no-cache")) {
            return true;
        }
        const auto max_age = cache_control_seconds(cc, "max-age");
        return max_age.has_value() && max_age.value() == 0;
    }

    bool request_no_store(const http_request& request) {
        const string_view cc = request.header(http_key::Cache_Control());
        return !cc.empty() && http_header_list_contains(cc, "no-store");
    }

    void set_not_modified_headers(http_response& res, const response_cache::cached_response& ch, const seconds age,
                                  const string_view cache_status = "HIT") {
        res.set_header(http_key::ETag(), ch.etag);
        const auto cache_control = stored_header(ch.headers, http_key::Cache_Control());
        res.set_header(http_key::Cache_Control(),
                       cache_control.empty() ? "max-age=" + to_string(ch.max_age.count()) : string(cache_control));
        const auto expires = stored_header(ch.headers, http_key::Expires());
        if (!expires.empty()) {
            res.set_header(http_key::Expires(), string(expires));
        }
        const auto vary = stored_header(ch.headers, http_key::Vary());
        if (!vary.empty()) {
            res.set_header(http_key::Vary(), string(vary));
        }
        res.set_header(http_key::Age(), to_string(age.count()));
        res.set_header("X-Cache", cache_status);
    }

    bool serve_cached(const response_cache::cached_response& cached, const http_request& request,
                      http_response& response, const string_view cache_status) {
        const auto age = seconds{datetime::now() - cached.cached_at};
        const auto if_none_match = request.header(http_key::If_None_Match());
        if (!if_none_match.empty() && etag_list_matches(if_none_match, cached.etag.view())) {
            response.status = http_status::not_modified;
            response.status_message = "Not Modified";
            set_not_modified_headers(response, cached, age, cache_status);
            return false;
        }
        if (if_none_match.empty()) {
            const auto if_modified_since = request.header(http_key::If_Modified_Since());
            if (!if_modified_since.empty()) {
                datetime since{};
                if (http_parse_cookie_date(if_modified_since, since)) {
                    datetime last_modified = cached.cached_at;
                    const auto stored = stored_header(cached.headers, http_key::Last_Modified());
                    datetime parsed_modified{};
                    if (!stored.empty() && http_parse_cookie_date(stored, parsed_modified)) {
                        last_modified = parsed_modified;
                    }
                    if (seconds{since - last_modified}.count() >= 0) {
                        response.status = http_status::not_modified;
                        response.status_message = "Not Modified";
                        set_not_modified_headers(response, cached, age, cache_status);
                        return false;
                    }
                }
            }
        }
        response.status = cached.status;
        response.status_message = cached.status_message;
        response.headers = cached.headers;
        response.body = cached.body;
        response.set_header(http_key::ETag(), cached.etag);
        response.set_header(http_key::Age(), to_string(age.count()));
        response.set_header("X-Cache", cache_status);
        return false;
    }

    seconds effective_max_age(const http_response& response, const seconds fallback, const bool shared_cache) {
        const string_view cc = response.header(http_key::Cache_Control());
        const auto private_max_age = cache_control_seconds(cc, "max-age");
        if (shared_cache) {
            const auto shared_max_age = cache_control_seconds(cc, "s-maxage");
            if (shared_max_age.has_value()) {
                return seconds{shared_max_age.value()};
            }
        }
        if (private_max_age.has_value()) {
            return seconds{private_max_age.value()};
        }
        const auto expires = response.header(http_key::Expires());
        if (!expires.empty()) {
            datetime expires_at{};
            if (http_parse_cookie_date(expires, expires_at)) {
                const auto remaining = seconds{expires_at - datetime::now()};
                return remaining.count() > 0 ? remaining : seconds{0};
            }
        }
        return fallback;
    }

    response_cache::cached_response make_cached_response(const http_response& response, const seconds max_age) {
        response_cache::cached_response cached;
        cached.status = response.status;
        cached.status_message = response.status_message;
        cached.headers = response.headers;
        cached.body = response.body;
        cached.etag = response_cache::generate_etag(response.body.view());
        cached.cached_at = datetime::now();
        cached.max_age = max_age;
        cached.vary = normalize_vary_spec(stored_header(response.headers, http_key::Vary()));
        const string_view cc = stored_header(response.headers, http_key::Cache_Control());
        cached.must_revalidate = http_header_list_contains(cc, "must-revalidate");
        return cached;
    }
} // namespace


optional<response_cache::cached_response> response_cache::get_locked(const string& key) {
    const auto it = entries_.find(key);
    if (it == entries_.end()) {
        ++misses_;
        return none;
    }

    auto& entry = it->second;
    const auto age = seconds{datetime::now() - entry.response.cached_at};

    if (age >= entry.response.max_age) {
        // Expired entries are never served, including must-revalidate ones; the origin has to be contacted again.
        entries_.erase(it);
        ++misses_;
        ++stale_;
        return none;
    }

    entry.last_access_ms = current_time_ms();
    ++hits_;

    return entry.response;
}

void response_cache::put_locked(const string& key, cached_response&& cached) {
    if (entries_.size() >= max_entries) {
        evict_lru();
    }
    entries_[key] = {move(cached), current_time_ms()};
}

optional<response_cache::cached_response> response_cache::get(const string& key) {
    // Exclusive: get() updates last_access_ms (LRU bookkeeping),
    // so a shared lock here would be a data race with concurrent readers.
    lock<shared_mutex> lk(mutex_);
    return get_locked(key);
}

optional<response_cache::cached_response> response_cache::get_variant(const string& key, const http_request& request) {
    lock<shared_mutex> lk(mutex_);
    const auto spec_it = vary_specs_.find(key);
    if (spec_it == vary_specs_.end()) {
        return get_locked(key);
    }
    auto cached = get_locked(variant_key(key, spec_it->second.view(), request));
    if (cached) {
        ++variant_hits_;
    }
    return cached;
}

void response_cache::put(const string& key, const http_response& response, const seconds max_age) {
    if (response.body.size() > max_body_size.bytes()) {
        return;
    }

    cached_response cached;
    cached.status = response.status;
    cached.status_message = response.status_message;
    cached.headers = response.headers;
    cached.body = response.body;
    cached.etag = generate_etag(response.body.view());
    cached.cached_at = datetime::now();
    cached.max_age = max_age.count() > 0 ? max_age : default_max_age;
    cached.vary = normalize_vary_spec(stored_header(response.headers, http_key::Vary()));
    const string_view cc = stored_header(response.headers, http_key::Cache_Control());
    cached.must_revalidate = http_header_list_contains(cc, "must-revalidate");

    lock<shared_mutex> lk(mutex_);
    put_locked(key, move(cached));
}

void response_cache::put_variant(const string& base_key, const http_request& request, const http_response& response,
                                 const seconds max_age) {
    const string vary_spec = normalize_vary_spec(stored_header(response.headers, http_key::Vary()));
    if (vary_spec == "*" || response.body.size() > max_body_size.bytes()) {
        return;
    }

    cached_response cached;
    cached.status = response.status;
    cached.status_message = response.status_message;
    cached.headers = response.headers;
    cached.body = response.body;
    cached.etag = generate_etag(response.body.view());
    cached.cached_at = datetime::now();
    cached.max_age = max_age.count() > 0 ? max_age : default_max_age;
    cached.vary = vary_spec;
    const string_view cc = stored_header(response.headers, http_key::Cache_Control());
    cached.must_revalidate = http_header_list_contains(cc, "must-revalidate");

    lock<shared_mutex> lk(mutex_);

    const auto spec_it = vary_specs_.find(base_key);
    const bool spec_changed = spec_it == vary_specs_.end() || spec_it->second != vary_spec;
    if (spec_changed) {
        erase_variants_locked(base_key);
        if (vary_spec.empty()) {
            vary_specs_.erase(base_key);
        } else {
            vary_specs_[base_key] = vary_spec;
        }
    }

    const string key = vary_spec.empty() ? base_key : variant_key(base_key, vary_spec.view(), request);
    put_locked(key, move(cached));
}

void response_cache::remove(const string& key) {
    lock<shared_mutex> lk(mutex_);
    vary_specs_.erase(key);
    erase_variants_locked(key);
}

void response_cache::erase_variants_locked(const string& base_key) {
    entries_.erase(base_key);
    const string prefix = base_key + '\x1f';
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->first.starts_with(prefix.view())) {
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
}

void response_cache::cleanup() {
    lock<shared_mutex> lk(mutex_);
    const auto now = datetime::now();
    for (auto it = entries_.begin(); it != entries_.end();) {
        const auto age = seconds{now - it->second.response.cached_at};
        if (age >= it->second.response.max_age) {
            it = entries_.erase(it);
            ++stale_;
        } else {
            ++it;
        }
    }
}

void response_cache::clear() {
    lock<shared_mutex> lk(mutex_);
    entries_.clear();
    vary_specs_.clear();
}

string response_cache::generate_etag(const string_view body) {
    const auto hash = SHA1::hash_hex({reinterpret_cast<const byte_t*>(body.data()), body.size()});
    return "\"" + hash + "\"";
}

string response_cache::build_key(const http_method& method, const string_view url) {
    return method.to_string() + ":" + url;
}

string response_cache::build_key(const http_method& method, const string_view scheme, const string_view host,
                                 const string_view url) {
    if (host.empty()) {
        // Requests without an authority (HTTP/1.0, synthetic tests) keep the legacy key.
        return build_key(method, url);
    }
    return method.to_string() + ":" + string(scheme) + "://" + string(host).lowercase() + string(url);
}

void response_cache::evict_lru() {
    if (entries_.empty()) {
        return;
    }

    uint64_t oldest_ms = numeric_traits<uint64_t>::max();
    string oldest_key;

    for (const auto& kv: entries_) {
        if (kv.second.last_access_ms < oldest_ms) {
            oldest_ms = kv.second.last_access_ms;
            oldest_key = kv.first;
        }
    }

    if (!oldest_key.empty()) {
        entries_.erase(oldest_key);
        ++evictions_;
    }
}

response_cache::cache_stats response_cache::stats() const {
    shared_lock<shared_mutex> lk(mutex_);
    cache_stats snapshot;
    snapshot.hits = hits_;
    snapshot.misses = misses_;
    snapshot.variant_hits = variant_hits_;
    snapshot.evictions = evictions_;
    snapshot.stale = stale_;
    snapshot.entries = entries_.size();
    for (const auto& kv: entries_) {
        snapshot.bytes += kv.second.response.body.size();
    }
    return snapshot;
}

void response_cache::reset_stats() {
    lock<shared_mutex> lk(mutex_);
    hits_ = 0;
    misses_ = 0;
    variant_hits_ = 0;
    evictions_ = 0;
    stale_ = 0;
}

response_cache::cache_stats cache_filter::stats() const {
    return cache_ != nullptr ? cache_->stats() : response_cache::cache_stats{};
}

cache_filter_shared_stats cache_filter::shared_stats() const {
    cache_filter_shared_stats snapshot;
    if (shared_cache_ != nullptr) {
        const auto store_stats = shared_cache_->stats();
        snapshot.hits = store_stats.hits;
        snapshot.misses = store_stats.misses;
        snapshot.errors = store_stats.errors;
        snapshot.writes = store_stats.writes;
        snapshot.redirects = store_stats.redirects;
    }
    return snapshot;
}

bool cache_filter::pre_filter(http_request& request, http_response& response) {
    if (!enabled || (cache_ == nullptr && shared_cache_ == nullptr)) {
        return true;
    }
    if (cache_only_get && !request.method.is_get() && !request.method.is_head()) {
        return true;
    }
    // Shared caches must not reuse a response to an authenticated request
    // unless the origin explicitly opts in (RFC 9111 §3.5); be conservative.
    if (!request.header(http_key::Authorization()).empty()) {
        return true;
    }
    if (!cache_with_cookies &&
        (!request.header(http_key::Cookie()).empty() || request.session.materialized() != nullptr)) {
        return true;
    }
    if (request_forces_revalidation(request)) {
        response.set_header("X-Cache", "MISS");
        return true;
    }

    const http_method cache_method = request.method.is_head() ? http_method::GET() : request.method;
    const string base_key = cache_key_for(cache_method, request);

    if (shared_cache_ != nullptr) {
        const auto shared = shared_cache_->get(base_key);
        if (shared) {
            return serve_cached(*shared, request, response, "HIT-SHARED");
        }
        response.set_header("X-Cache", "MISS");
    }

    if (cache_ == nullptr) {
        return true;
    }
    const auto cached = cache_->get_variant(base_key, request);
    if (!cached) {
        response.set_header("X-Cache", "MISS");
        return true;
    }
    return serve_cached(*cached, request, response, "HIT");
}

void cache_filter::post_filter(http_request& request, http_response& response) {
    if (!enabled || (cache_ == nullptr && shared_cache_ == nullptr)) {
        return;
    }
    // HEAD responses must never be written under the GET cache key.
    if (request.method.is_head()) {
        return;
    }
    if (cache_only_get && !request.method.is_get()) {
        return;
    }
    if (response.status != http_status::ok) {
        return;
    }
    if (!request.header(http_key::Authorization()).empty()) {
        return;
    }
    if (!cache_with_cookies &&
        (!request.header(http_key::Cookie()).empty() || request.session.materialized() != nullptr)) {
        return;
    }
    if (request_no_store(request)) {
        return;
    }
    if (response.has_header(http_key::Set_Cookie()) || (!cache_with_cookies && !response.cookies.empty())) {
        // Do not share a user-specific response.
        return;
    }

    const string_view cc = response.header(http_key::Cache_Control());
    if (http_header_list_contains(cc, "no-store") || http_header_list_contains(cc, "no-cache") ||
        http_header_list_contains(cc, "private")) {
        return;
    }

    const seconds fallback = cache_ != nullptr
                                     ? cache_->default_max_age
                                     : (shared_cache_ != nullptr ? shared_cache_->default_ttl() : seconds{60});
    const seconds max_age = effective_max_age(response, fallback, shared_cache_ != nullptr);
    if (max_age.count() <= 0) {
        return;
    }

    const http_method cache_method = request.method.is_head() ? http_method::GET() : request.method;
    const string base_key = cache_key_for(cache_method, request);

    if (cache_ != nullptr) {
        cache_->put_variant(base_key, request, response, max_age);
    }

    if (shared_cache_ != nullptr) {
        // Variants are local-only;
        // storing a Vary response under the base key would mix different negotiated representations.
        if (response.header(http_key::Vary()).empty()) {
            shared_cache_->put(base_key, make_cached_response(response, max_age), max_age);
        }
    }
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
