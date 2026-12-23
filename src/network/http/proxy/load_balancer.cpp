#include <NeForce/core/async/future/promise.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/sync/condition_variable.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/numeric/random.hpp>
#include <NeForce/network/http/proxy/load_balancer.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

struct load_balancer::health_pool : enable_shared_from_this<health_pool> {
    static constexpr size_t max_workers = 4;
    static constexpr size_t max_pending = 64;

    mutex mutex_;
    condition_variable cv_;
    deque<function<void()>> jobs_;
    vector<thread> workers_;
    size_t pending_{0};
    bool stopping_{false};

    ~health_pool() {
        {
            lock<mutex> lk(mutex_);
            stopping_ = true;
            jobs_.clear();
            pending_ = 0;
        }
        cv_.notify_all();
        for (auto& worker: workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    }

    NEFORCE_NODISCARD bool submit(function<void()> job) {
        {
            lock<mutex> lk(mutex_);
            if (stopping_ || pending_ >= max_pending) {
                return false;
            }
            if (workers_.size() < max_workers) {
                workers_.emplace_back([this] { worker_loop(); });
            }
            jobs_.push_back(move(job));
            ++pending_;
        }
        cv_.notify_one();
        return true;
    }

    void worker_loop() {
        for (;;) {
            function<void()> job;
            {
                unique_lock<mutex> lk(mutex_);
                cv_.wait(lk, [this] { return stopping_ || !jobs_.empty(); });
                if (stopping_) {
                    return;
                }
                job = move(jobs_.front());
                jobs_.pop_front();
                --pending_;
            }
            try {
                job();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
            }
        }
    }
};

void load_balancer::mark_failure(const shared_ptr<backend>& backend) {
    if (!backend) {
        return;
    }
    const size_t failures = backend->consecutive_failures.fetch_add(1, memory_order_relaxed) + 1;
    if (failures >= max_failures_.load(memory_order_relaxed)) {
        backend->healthy.store(false, memory_order_relaxed);
    }
}

load_balancer::load_balancer() :
health_pool_(make_shared<health_pool>()) {}

load_balancer::~load_balancer() = default;

void load_balancer::add_backend(load_balancer::backend backend) {
    lock<mutex> lk(mutex_);
    backends_.push_back(make_shared<load_balancer::backend>(move(backend)));
}

void load_balancer::remove_backend(const string& host, ports port) {
    lock<mutex> lk(mutex_);
    for (auto it = backends_.begin(); it != backends_.end(); ++it) {
        if ((*it)->host == host && (*it)->port == port) {
            backends_.erase(it);
            return;
        }
    }
}

void load_balancer::set_strategy(strategy s) {
    lock<mutex> lk(mutex_);
    strategy_ = s;
}

void load_balancer::set_health_check(health_check_handler handler) {
    lock<mutex> lk(mutex_);
    health_checker_ = move(handler);
}

void load_balancer::set_max_failures(size_t max) { max_failures_ = max; }

void load_balancer::set_health_check_interval(milliseconds ms) {
    lock<mutex> lk(mutex_);
    health_check_interval_ = ms;
}

void load_balancer::set_health_check_timeout(milliseconds ms) {
    lock<mutex> lk(mutex_);
    health_check_timeout_ = ms;
}

shared_ptr<load_balancer::backend> load_balancer::acquire_backend() {
    lock<mutex> lk(mutex_);

    if (backends_.empty()) {
        return {};
    }

    switch (strategy_) {
        case strategy::round_robin:
            return select_round_robin();
        case strategy::least_connections:
            return select_least_connections();
        case strategy::weighted:
            return select_weighted();
        case strategy::random:
            return select_random();
    }
    return {};
}

void load_balancer::release_backend(const shared_ptr<backend>& backend) noexcept {
    if (backend) {
        backend->active_connections.fetch_sub(1, memory_order_relaxed);
    }
}

bool load_balancer::run_health_check(const health_check_handler& checker,
                                     const shared_ptr<load_balancer::backend>& backend,
                                     const milliseconds timeout) const {
    if (!checker) {
        return true;
    }
    if (!backend) {
        return false;
    }
    if (timeout.count() <= 0) {
        try {
            return checker(*backend);
        } catch (...) {
            return false;
        }
    }
    if (!health_pool_) {
        return false;
    }

    auto promise = make_shared<_NEFORCE promise<bool>>();
    auto future = promise->get_future();
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    health_check_handler callback = checker;
    shared_ptr<load_balancer::backend> target = backend;
    auto job = [promise, callback, target]() {
        bool ok = false;
        try {
            ok = callback(*target);
        } catch (...) {
            ok = false;
        }
        try {
            promise->set_value(ok);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    };
    try {
        if (!health_pool_->submit(move(job))) {
            return false;
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        return false;
    }

    if (future.wait_for(milliseconds(timeout.count())) != future_status::ready) {
        return false;
    }
    try {
        return future.get();
    } catch (...) {
        return false;
    }
}

void load_balancer::run_health_checks() {
    vector<shared_ptr<backend>> snapshot;
    health_check_handler checker;
    milliseconds interval{0};
    milliseconds timeout{0};
    size_t failure_threshold = 1;
    {
        lock<mutex> lk(mutex_);
        snapshot = backends_;
        checker = health_checker_;
        interval = health_check_interval_;
        timeout = health_check_timeout_;
        failure_threshold = max_failures_.load();
    }

    const auto now_ms = static_cast<uint64_t>(steady_clock::now().since_epoch().count() / 1'000'000);
    const auto interval_ms = static_cast<uint64_t>(interval.count() > 0 ? interval.count() : 0);

    for (const auto& backend: snapshot) {
        const uint64_t last = backend->last_health_check_ms.load();
        if (interval_ms > 0 && now_ms - last < interval_ms) {
            continue;
        }
        backend->last_health_check_ms = now_ms;

        // User callbacks run without holding mutex_
        // so they may re-enter the load balancer (select_backend, mark_failure, ...).
        const bool ok = checker ? run_health_check(checker, backend, timeout) : true;
        if (ok) {
            backend->healthy = true;
            backend->consecutive_failures = 0;
        } else {
            const size_t failures = ++backend->consecutive_failures;
            if (failures >= failure_threshold) {
                backend->healthy = false;
            }
        }
    }
}

bool load_balancer::execute_with_failover(const http_method& method, size_t max_attempts,
                                          const failover_attempt_handler& attempt, const bool retry_non_idempotent) {
    if (!attempt) {
        return false;
    }

    const bool idempotent = method.is_get() || method.is_head() || method.is_put() || method.is_delete() ||
                            method.is_options() || method.is_trace();
    size_t attempts = max_attempts == 0 ? 1 : max_attempts;

    while (attempts-- > 0) {
        auto backend = acquire_backend();
        if (!backend) {
            return false;
        }

        bool connection_failed = false;
        bool succeeded = false;
        try {
            succeeded = attempt(backend, connection_failed);
        } catch (...) {
            release_backend(backend);
            throw;
        }

        if (succeeded) {
            release_backend(backend);
            return true;
        }

        if (connection_failed) {
            mark_failure(backend);
        }
        release_backend(backend);

        // Only retry idempotent requests, and only on transport failures.
        if (!connection_failed || (!idempotent && !retry_non_idempotent)) {
            return false;
        }
    }

    return false;
}

vector<string> load_balancer::backend_hosts() const {
    lock<mutex> lk(mutex_);
    vector<string> hosts;
    for (const auto& b: backends_) {
        hosts.push_back(b->host + ":" + to_string(b->port.value()));
    }
    return hosts;
}

size_t load_balancer::backend_count() const {
    lock<mutex> lk(mutex_);
    return backends_.size();
}

load_balancer::strategy load_balancer::lb_strategy() const {
    lock<mutex> lk(mutex_);
    return strategy_;
}

size_t load_balancer::healthy_count() const {
    lock<mutex> lk(mutex_);
    size_t count = 0;
    for (const auto& b: backends_) {
        if (b->healthy.load()) {
            count++;
        }
    }
    return count;
}

bool load_balancer::is_healthy(const string& host, ports port) const {
    lock<mutex> lk(mutex_);
    for (const auto& backend: backends_) {
        if (backend->host == host && backend->port == port) {
            return backend->healthy.load();
        }
    }
    return true;
}

load_balancer::backend::backend(string h, ports p, string s, size_t w) :
host(move(h)),
port(p),
scheme(move(s)),
weight(w) {}

shared_ptr<load_balancer::backend> load_balancer::select_round_robin() {
    size_t attempts = 0;
    while (attempts < backends_.size()) {
        const size_t idx = rr_counter_++ % backends_.size();
        if (backends_[idx]->healthy.load()) {
            ++backends_[idx]->active_connections;
            return backends_[idx];
        }
        attempts++;
    }
    return {};
}

shared_ptr<load_balancer::backend> load_balancer::select_least_connections() {
    shared_ptr<backend> best;
    size_t min_conn = numeric_traits<size_t>::max();
    for (const auto& b: backends_) {
        if (b->healthy.load()) {
            const size_t conn = b->active_connections.load();
            if (conn < min_conn) {
                min_conn = conn;
                best = b;
            }
        }
    }
    if (best) {
        ++best->active_connections;
    }
    return best;
}

shared_ptr<load_balancer::backend> load_balancer::select_weighted() {
    size_t total_weight = 0;
    for (const auto& b: backends_) {
        if (b->healthy.load()) {
            total_weight += b->weight;
        }
    }
    if (total_weight == 0) {
        return {};
    }

    const auto target = secret::next_int<size_t>(total_weight);
    size_t cumulative = 0;
    for (const auto& b: backends_) {
        if (b->healthy.load()) {
            cumulative += b->weight;
            if (target < cumulative) {
                ++b->active_connections;
                return b;
            }
        }
    }
    return {};
}

shared_ptr<load_balancer::backend> load_balancer::select_random() {
    vector<shared_ptr<backend>> healthy;
    for (const auto& b: backends_) {
        if (b->healthy.load()) {
            healthy.push_back(b);
        }
    }
    if (healthy.empty()) {
        return {};
    }

    const auto idx = secret::next_int<size_t>(healthy.size());
    ++healthy[idx]->active_connections;
    return healthy[idx];
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
