#include <NeForce/network/http/http_client_pool.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

http_circuit_breaker::http_circuit_breaker(const size_t failure_threshold, const milliseconds open_duration,
                                           const size_t half_open_max) :
failure_threshold_(failure_threshold == 0 ? 1 : failure_threshold),
open_duration_(open_duration),
half_open_max_(half_open_max == 0 ? 1 : half_open_max) {}

bool http_circuit_breaker::allow() {
    if (state_ == http_circuit_state::closed) {
        return true;
    }
    if (state_ == http_circuit_state::open) {
        if (steady_clock::now() - opened_at_ >= open_duration_) {
            state_ = http_circuit_state::half_open;
            half_open_in_flight_ = 0;
            ++half_open_in_flight_;
            return true;
        }
        return false;
    }
    if (half_open_in_flight_ >= half_open_max_) {
        return false;
    }
    ++half_open_in_flight_;
    return true;
}

void http_circuit_breaker::on_success() {
    state_ = http_circuit_state::closed;
    failures_ = 0;
    half_open_in_flight_ = 0;
}

void http_circuit_breaker::on_failure() {
    if (state_ == http_circuit_state::half_open) {
        state_ = http_circuit_state::open;
        opened_at_ = steady_clock::now();
        failures_ = failure_threshold_;
        half_open_in_flight_ = 0;
        return;
    }
    ++failures_;
    if (failures_ >= failure_threshold_) {
        state_ = http_circuit_state::open;
        opened_at_ = steady_clock::now();
        half_open_in_flight_ = 0;
    }
}

void http_circuit_breaker::release_permit() {
    if (state_ == http_circuit_state::half_open && half_open_in_flight_ > 0) {
        --half_open_in_flight_;
    }
}

struct http_client_pool::impl {
    struct idle_client {
        unique_ptr<http_client> client;
        steady_clock::time_point since;
    };

    struct host_pool {
        vector<idle_client> idle;
        size_t total = 0;
    };

    reactor* ioc = nullptr;
    http_client_pool_config config;
    http_client::config client_config;
    mutable mutex mutex_;
    flat_unordered_map<string, host_pool> hosts;
    flat_unordered_map<string, unique_ptr<http_circuit_breaker>> breakers;
    size_t total_all = 0;
    http_client_pool_stats stats;

    http_circuit_breaker& breaker_for(const string& host) {
        auto it = breakers.find(host);
        if (it == breakers.end()) {
            const auto open_duration = milliseconds(config.open_duration.count());
            breakers[host] = make_unique<http_circuit_breaker>(config.failure_threshold, open_duration,
                                                               config.half_open_max_requests);
            it = breakers.find(host);
        }
        return *it->second;
    }

    void evict_expired_locked(host_pool& pool, const steady_clock::time_point now) {
        for (auto it = pool.idle.begin(); it != pool.idle.end();) {
            if (config.idle_timeout > milliseconds(0) && now - it->since >= config.idle_timeout) {
                --pool.total;
                ++stats.evicted_idle;
                it = pool.idle.erase(it);
            } else {
                ++it;
            }
        }
    }

    void evict_all_expired_locked() {
        const auto now = steady_clock::now();
        vector<string> dead_hosts;
        for (auto& entry: hosts) {
            evict_expired_locked(entry.second, now);
            if (entry.second.total == 0 && entry.second.idle.empty()) {
                dead_hosts.emplace_back(entry.first);
            }
        }
        for (const auto& host: dead_hosts) {
            hosts.erase(host);
            erase_breaker_if_closed(host);
        }
    }

    void erase_breaker_if_closed(const string& host) {
        const auto it = breakers.find(host);
        if (it != breakers.end() && it->second->state() == http_circuit_state::closed) {
            breakers.erase(it);
        }
    }

    void release_locked(const string& host, unique_ptr<http_client> client, const bool keep) {
        const auto it = hosts.find(host);
        if (it == hosts.end()) {
            return;
        }
        host_pool& pool = it->second;
        if (keep && pool.idle.size() < config.max_idle_connections_per_host) {
            pool.idle.push_back(idle_client{move(client), steady_clock::now()});
            return;
        }
        if (pool.total > 0) {
            --pool.total;
        }
        if (total_all > 0) {
            --total_all;
        }
        if (!keep) {
            ++stats.evicted_idle;
        }
        if (pool.total == 0 && pool.idle.empty()) {
            hosts.erase(host);
            // Keep an open/half-open breaker so pruning a host must not silently reset its circuit state.
            erase_breaker_if_closed(host);
        }
    }

    void refresh_totals_locked() {
        stats.hosts = 0;
        stats.idle_connections = 0;
        stats.total_connections = 0;
        for (const auto& entry: hosts) {
            if (entry.second.total == 0) {
                continue;
            }
            ++stats.hosts;
            stats.idle_connections += entry.second.idle.size();
            stats.total_connections += entry.second.total;
        }
    }
};

http_client_pool::http_client_pool(reactor& ioc, const size_t size, http_client::config config) :
impl_(make_unique<impl>()) {
    impl_->ioc = &ioc;
    const size_t count = size == 0 ? 1 : size;
    impl_->config.max_connections_per_host = count;
    impl_->config.max_idle_connections_per_host = count;
    impl_->config.max_total_connections = max(impl_->config.max_total_connections, count);
    impl_->client_config = move(config);
}

http_client_pool::http_client_pool(reactor& ioc, const http_client_pool_config& pool_config,
                                   http_client::config config) :
impl_(make_unique<impl>()) {
    impl_->ioc = &ioc;
    impl_->config = pool_config;
    if (impl_->config.max_connections_per_host == 0) {
        impl_->config.max_connections_per_host = 1;
    }
    impl_->config.max_total_connections =
            max(impl_->config.max_total_connections, impl_->config.max_connections_per_host);
    impl_->client_config = move(config);
}

http_client_pool::~http_client_pool() = default;

void http_client_pool::prune() {
    lock<mutex> lk(impl_->mutex_);
    impl_->evict_all_expired_locked();
    impl_->refresh_totals_locked();
}

http_client_response http_client_pool::request(const http_client_request& request) {
    http_client* leased = nullptr;
    {
        lock<mutex> lk(impl_->mutex_);
        auto& breaker = impl_->breaker_for(request.host);
        if (!breaker.allow()) {
            ++impl_->stats.rejected_circuit;
            http_client_response response;
            response.status = http_status::service_unavailable;
            response.body = "circuit open";
            return response;
        }
        if (impl_->hosts.find(request.host) == impl_->hosts.end() && impl_->hosts.size() >= impl_->config.max_hosts) {
            breaker.release_permit();
            ++impl_->stats.rejected_pool;
            http_client_response response;
            response.status = http_status::service_unavailable;
            response.body = "connection pool host limit reached";
            return response;
        }

        auto& pool = impl_->hosts[request.host];
        impl_->evict_expired_locked(pool, steady_clock::now());

        if (!pool.idle.empty()) {
            leased = pool.idle.back().client.release();
            pool.idle.pop_back();
            ++impl_->stats.reuses;
        } else if (pool.total < impl_->config.max_connections_per_host &&
                   impl_->total_all < impl_->config.max_total_connections) {
            pool.total += 1;
            ++impl_->total_all;
            try {
                leased = new http_client(*impl_->ioc, impl_->client_config);
                ++impl_->stats.created;
            } catch (...) {
                --pool.total;
                --impl_->total_all;
                breaker.release_permit();
                throw;
            }
        } else {
            breaker.release_permit();
            ++impl_->stats.rejected_pool;
            http_client_response response;
            response.status = http_status::service_unavailable;
            response.body = "connection pool exhausted";
            return response;
        }
        ++impl_->stats.requests;
    }

    http_client_response response;
    bool succeeded = false;
    try {
        response = leased->request(request);
        succeeded = static_cast<uint16_t>(response.status) < 500;
    } catch (...) {
        lock<mutex> lk(impl_->mutex_);
        impl_->breaker_for(request.host).on_failure();
        impl_->release_locked(request.host, unique_ptr<http_client>(leased), false);
        impl_->refresh_totals_locked();
        throw;
    }
    {
        lock<mutex> lk(impl_->mutex_);
        if (succeeded) {
            impl_->breaker_for(request.host).on_success();
        } else {
            impl_->breaker_for(request.host).on_failure();
        }
        impl_->release_locked(request.host, unique_ptr<http_client>(leased), succeeded);
        impl_->refresh_totals_locked();
    }
    return response;
}

http_client_pool_stats http_client_pool::stats() const {
    lock<mutex> lk(impl_->mutex_);
    impl_->refresh_totals_locked();
    return impl_->stats;
}

http_circuit_state http_client_pool::state(const string& host) {
    lock<mutex> lk(impl_->mutex_);
    return impl_->breaker_for(host).state();
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
