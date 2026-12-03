#include <NeForce/network/dns/dns_server_pool.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/numeric/random/distribution.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    // Weight of the newest RTT sample in the exponential moving average.
    // A fairly low value damps single spikes while still adapting within a few queries.
    constexpr double rtt_ema_alpha = 0.2;

    milliseconds clamp_timeout(int64_t value, const milliseconds min_timeout, const milliseconds max_timeout) noexcept {
        milliseconds result{value};
        if (result < min_timeout) {
            result = min_timeout;
        }
        if (result > max_timeout) {
            result = max_timeout;
        }
        return result;
    }

    void validate_config(const dns_server_pool::config& config) {
        if (config.isolation_time < milliseconds{0}) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool isolation_time must not be negative"));
        }
        if (!(config.probe_probability >= 0.0 && config.probe_probability <= 1.0)) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool probe_probability must be in [0, 1]"));
        }
        if (config.min_timeout < milliseconds{0}) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool min_timeout must not be negative"));
        }
        if (config.max_timeout < config.min_timeout) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool max_timeout must not be less than min_timeout"));
        }
        if (config.default_timeout < milliseconds{0}) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool default_timeout must not be negative"));
        }
    }

    void deduplicate(vector<dns_server>& servers) {
        vector<dns_server> unique;
        unique.reserve(servers.size());
        for (const auto& server: servers) {
            bool duplicate = false;
            for (const auto& existing: unique) {
                if (existing.address == server.address) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                unique.push_back(server);
            }
        }
        servers = move(unique);
    }
} // namespace


dns_server_pool::dns_server_pool() :
dns_server_pool(config()) {}

dns_server_pool::dns_server_pool(config config) :
config_(config),
rng_(static_cast<uint32_t>(config.probe_seed != 0 ? config.probe_seed : random_seed())) {
    validate_config(config_);
}

void dns_server_pool::add_server(const string& address, const ports port) {
    if (address.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool address must not be empty"));
    }

    lock<mutex> guard(mutex_);
    const size_t index = find_index(address);
    if (index < servers_.size()) {
        servers_[index].port = port;
        return;
    }

    dns_server server;
    server.address = address;
    server.port = port;
    servers_.push_back(server);
}

void dns_server_pool::add_server(const dns_server& server) {
    if (server.address.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool address must not be empty"));
    }

    lock<mutex> guard(mutex_);
    const size_t index = find_index(server.address);
    if (index < servers_.size()) {
        servers_[index] = server;
        return;
    }
    servers_.push_back(server);
}

void dns_server_pool::set_servers(const vector<string>& addresses, const ports port) {
    vector<dns_server> servers;
    servers.reserve(addresses.size());
    for (const auto& address: addresses) {
        if (address.empty()) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool address must not be empty"));
        }
        dns_server server;
        server.address = address;
        server.port = port;
        servers.push_back(move(server));
    }
    deduplicate(servers);

    lock<mutex> guard(mutex_);
    servers_ = move(servers);
    rotate_position_ = 0;
}

void dns_server_pool::set_servers(const vector<dns_server>& servers) {
    vector<dns_server> next = servers;
    for (const auto& server: next) {
        if (server.address.empty()) {
            NEFORCE_THROW_EXCEPTION(value_exception("dns_server_pool address must not be empty"));
        }
    }
    deduplicate(next);

    lock<mutex> guard(mutex_);
    servers_ = move(next);
    rotate_position_ = 0;
}

vector<dns_server> dns_server_pool::candidates() {
    lock<mutex> guard(mutex_);
    vector<dns_server> result;
    const size_t count = servers_.size();
    if (count == 0) {
        return result;
    }

    const auto now = steady_clock::now();
    const size_t start = config_.rotate ? rotate_position_ % count : 0;
    vector<size_t> available;
    vector<size_t> isolated;
    vector<size_t> rank(count, 0);
    available.reserve(count);
    isolated.reserve(count);

    for (size_t offset = 0; offset < count; ++offset) {
        const size_t index = (start + offset) % count;
        rank[index] = offset;
        if (now < servers_[index].isolation_until) {
            isolated.push_back(index);
        } else {
            available.push_back(index);
        }
    }

    sort(available.begin(), available.end(), [this, &rank](const size_t lhs, const size_t rhs) {
        const dns_server& left = servers_[lhs];
        const dns_server& right = servers_[rhs];
        if (left.consecutive_failures != right.consecutive_failures) {
            return left.consecutive_failures < right.consecutive_failures;
        }
        const milliseconds left_rtt = left.successes > 0 ? left.rtt_ema : config_.default_timeout;
        const milliseconds right_rtt = right.successes > 0 ? right.rtt_ema : config_.default_timeout;
        if (left_rtt != right_rtt) {
            return left_rtt < right_rtt;
        }
        if (left.last_used != right.last_used) {
            return left.last_used < right.last_used;
        }
        return rank[lhs] < rank[rhs];
    });

    sort(isolated.begin(), isolated.end(), [this, &rank](const size_t lhs, const size_t rhs) {
        if (servers_[lhs].isolation_until != servers_[rhs].isolation_until) {
            return servers_[lhs].isolation_until < servers_[rhs].isolation_until;
        }
        return rank[lhs] < rank[rhs];
    });

    if (config_.rotate) {
        rotate_position_ = (rotate_position_ + 1) % count;
    }

    for (const size_t index: available) {
        servers_[index].last_used = now;
        result.push_back(servers_[index]);
    }
    for (const size_t index: isolated) {
        if (bernoulli(rng_, config_.probe_probability)) {
            servers_[index].last_used = now;
            result.push_back(servers_[index]);
        }
    }
    return result;
}

void dns_server_pool::record_success(const string& address, const milliseconds rtt) {
    lock<mutex> guard(mutex_);
    const size_t index = find_index(address);
    if (index >= servers_.size()) {
        return;
    }

    dns_server& server = servers_[index];
    const int64_t sample = rtt.count() > 0 ? rtt.count() : 0;
    if (server.successes == 0) {
        server.rtt_ema = milliseconds{sample};
    } else {
        const double average = rtt_ema_alpha * static_cast<double>(sample) +
                               (1.0 - rtt_ema_alpha) * static_cast<double>(server.rtt_ema.count());
        server.rtt_ema = milliseconds{static_cast<int64_t>(round(average + 0.5))};
    }
    ++server.successes;
    server.consecutive_failures = 0;
    server.isolation_until = steady_clock::time_point{};
}

void dns_server_pool::record_failure(const string& address) {
    lock<mutex> guard(mutex_);
    const size_t index = find_index(address);
    if (index >= servers_.size()) {
        return;
    }

    dns_server& server = servers_[index];
    if (server.consecutive_failures < numeric_traits<uint32_t>::max()) {
        ++server.consecutive_failures;
    }
    if (config_.max_failures > 0 && server.consecutive_failures >= config_.max_failures) {
        server.isolation_until = steady_clock::now() + config_.isolation_time;
    }
}

milliseconds dns_server_pool::timeout_for(const string& address) const {
    lock<mutex> guard(mutex_);
    int64_t value = config_.default_timeout.count();
    const size_t index = find_index(address);
    if (index < servers_.size()) {
        const dns_server& server = servers_[index];
        if (server.successes > 0) {
            value = 5 * server.rtt_ema.count();
        }
        if (server.consecutive_failures > 0) {
            // Each consecutive failure doubles the timeout;
            // cap the shift so the multiplication cannot overflow before the clamp is applied.
            const uint32_t shift = server.consecutive_failures > 20 ? 20 : server.consecutive_failures;
            value *= static_cast<int64_t>(1) << shift;
        }
    }
    return clamp_timeout(value, config_.min_timeout, config_.max_timeout);
}

void dns_server_pool::reset() noexcept {
    lock<mutex> guard(mutex_);
    for (auto& server: servers_) {
        server.consecutive_failures = 0;
        server.successes = 0;
        server.rtt_ema = milliseconds{0};
        server.isolation_until = steady_clock::time_point{};
        server.last_used = steady_clock::time_point{};
    }
    rotate_position_ = 0;
}

vector<dns_server> dns_server_pool::snapshot() const {
    lock<mutex> guard(mutex_);
    return servers_;
}

size_t dns_server_pool::size() const noexcept {
    lock<mutex> guard(mutex_);
    return servers_.size();
}

bool dns_server_pool::empty() const noexcept {
    lock<mutex> guard(mutex_);
    return servers_.empty();
}

size_t dns_server_pool::find_index(const string& address) const {
    for (size_t index = 0; index < servers_.size(); ++index) {
        if (servers_[index].address == address) {
            return index;
        }
    }
    return servers_.size();
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
