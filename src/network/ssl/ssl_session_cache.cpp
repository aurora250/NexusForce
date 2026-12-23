#include <NeForce/core/string/format.hpp>
#include <NeForce/network/ssl/ssl_session_cache.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t max_session_cache_endpoints = 1024;

    string session_key(const string& host, const ports port) { return format("{}:{}", host, port.value()); }

    NEFORCE_NODISCARD bool session_expired(const shared_ptr<tls_session>& session) noexcept {
        return !session || !session->resumable();
    }
} // namespace


ssl_session_cache::~ssl_session_cache() { clear(); }

void ssl_session_cache::purge_expired_locked(vector<shared_ptr<tls_session>>& slot) {
    size_t index = 0;
    while (index < slot.size()) {
        if (!session_expired(slot[index])) {
            ++index;
            continue;
        }
        slot.erase(slot.begin() + static_cast<vector<shared_ptr<tls_session>>::difference_type>(index));
        expired_.fetch_add(1, memory_order_relaxed);
    }
}

shared_ptr<tls_session> ssl_session_cache::take(const string& host, const ports port) {
    lock<mutex> lk(mutex_);
    const auto it = sessions_.find(session_key(host, port));
    if (it == sessions_.end() || it->second.empty()) {
        misses_.fetch_add(1, memory_order_relaxed);
        return {};
    }
    auto& slot = it->second;
    shared_ptr<tls_session> session = move(slot.back());
    slot.pop_back();
    hits_.fetch_add(1, memory_order_relaxed);
    if (slot.empty()) {
        sessions_.erase(it);
    }
    return session;
}

shared_ptr<tls_session> ssl_session_cache::acquire(const string& host, const ports port) { return take(host, port); }

void ssl_session_cache::store(const string& host, const ports port, shared_ptr<tls_session> session) {
    static constexpr size_t max_sessions_per_endpoint = 32;

    if (!session) {
        return;
    }
    lock<mutex> lk(mutex_);
    const string key = session_key(host, port);
    if (sessions_.find(key) == sessions_.end() && sessions_.size() >= max_session_cache_endpoints) {
        // Bound the endpoint table: drop the oldest-inserted endpoint together with its tickets.
        evicted_.fetch_add(sessions_.begin()->second.size(), memory_order_relaxed);
        sessions_.erase(sessions_.begin());
    }
    auto& slot = sessions_[key];
    purge_expired_locked(slot);
    while (slot.size() >= max_sessions_per_endpoint) {
        slot.erase(slot.begin());
        evicted_.fetch_add(1, memory_order_relaxed);
    }
    slot.push_back(move(session));
    stored_.fetch_add(1, memory_order_relaxed);
}

ssl_session_cache::stats ssl_session_cache::get_stats() const noexcept {
    stats result;
    result.hits = hits_.load(memory_order_relaxed);
    result.misses = misses_.load(memory_order_relaxed);
    result.stored = stored_.load(memory_order_relaxed);
    result.evicted = evicted_.load(memory_order_relaxed);
    result.expired = expired_.load(memory_order_relaxed);
    return result;
}

void ssl_session_cache::clear() {
    lock<mutex> lk(mutex_);
    sessions_.clear();
}

NEFORCE_END_NAMESPACE__
