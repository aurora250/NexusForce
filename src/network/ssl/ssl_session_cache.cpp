#include <NeForce/core/string/format.hpp>
#include <NeForce/network/ssl/ssl_session_cache.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    string session_key(const string& host, const ports port) { return format("{}:{}", host, port.value()); }

    NEFORCE_NODISCARD bool session_expired(void* session) noexcept {
        if (session == nullptr) {
            return true;
        }
        const auto* holder = static_cast<const shared_ptr<tls_session>*>(session);
        if (holder == nullptr || *holder == nullptr) {
            return false;
        }
        return !(*holder)->resumable();
    }
} // namespace


ssl_session_cache::session_handle::session_handle(void* session) noexcept :
session_(session) {}

ssl_session_cache::session_handle::~session_handle() { reset(); }

ssl_session_cache::session_handle::session_handle(session_handle&& other) noexcept :
session_(other.release()) {}

ssl_session_cache::session_handle& ssl_session_cache::session_handle::operator=(session_handle&& other) noexcept {
    if (this != &other) {
        reset();
        session_ = other.release();
    }
    return *this;
}

void ssl_session_cache::session_handle::reset() noexcept {
    if (session_ != nullptr) {
        ssl_stream::free_session(session_);
        session_ = nullptr;
    }
}

void* ssl_session_cache::session_handle::get() const noexcept { return session_; }

void* ssl_session_cache::session_handle::release() noexcept {
    void* released = session_;
    session_ = nullptr;
    return released;
}

ssl_session_cache::session_handle::operator bool() const noexcept { return session_ != nullptr; }

ssl_session_cache::~ssl_session_cache() { clear(); }

void ssl_session_cache::purge_expired_locked(vector<void*>& slot) {
    size_t index = 0;
    while (index < slot.size()) {
        if (!session_expired(slot[index])) {
            ++index;
            continue;
        }
        ssl_stream::free_session(slot[index]);
        slot.erase(slot.begin() + static_cast<vector<void*>::difference_type>(index));
        expired_.fetch_add(1, memory_order_relaxed);
    }
}

void* ssl_session_cache::take(const string& host, const ports port) {
    lock<mutex> lk(mutex_);
    const auto it = sessions_.find(session_key(host, port));
    if (it == sessions_.end() || it->second.empty()) {
        misses_.fetch_add(1, memory_order_relaxed);
        return nullptr;
    }
    auto& slot = it->second;
    void* session = slot.back();
    slot.pop_back();
    hits_.fetch_add(1, memory_order_relaxed);
    if (slot.empty()) {
        sessions_.erase(it);
    }
    return session;
}

void* ssl_session_cache::acquire(const string& host, const ports port) { return take(host, port); }

ssl_session_cache::session_handle ssl_session_cache::acquire_handle(const string& host, const ports port) {
    return session_handle(take(host, port));
}

void ssl_session_cache::store(const string& host, const ports port, void* session) {
    static constexpr size_t max_sessions_per_endpoint = 32;

    if (session == nullptr) {
        return;
    }
    session_handle guard(session);
    lock<mutex> lk(mutex_);
    auto& slot = sessions_[session_key(host, port)];
    purge_expired_locked(slot);
    while (slot.size() >= max_sessions_per_endpoint) {
        ssl_stream::free_session(slot.front());
        slot.erase(slot.begin());
        evicted_.fetch_add(1, memory_order_relaxed);
    }
    slot.push_back(guard.release());
    stored_.fetch_add(1, memory_order_relaxed);
}

void ssl_session_cache::store(const string& host, const ports port, session_handle session) {
    store(host, port, session.release());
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
    for (auto& entry: sessions_) {
        for (void* session: entry.second) {
            ssl_stream::free_session(session);
        }
    }
    sessions_.clear();
}

NEFORCE_END_NAMESPACE__
