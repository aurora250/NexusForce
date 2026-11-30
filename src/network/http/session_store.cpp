#include <NeForce/network/http/session_store.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

memory_session_store::memory_session_store() = default;

optional<http_session> memory_session_store::load(const string& id) {
    shared_lock<shared_mutex> lk(mutex_);
    const auto it = sessions_.find(id);
    if (it != sessions_.end() && it->second.is_valid()) {
        return optional<http_session>{it->second.clone()};
    }
    return none;
}

void memory_session_store::save(const http_session& session) {
    auto copy = session.clone();
    lock<shared_mutex> lk(mutex_);
    sessions_[copy.id] = move(copy);
}

void memory_session_store::remove(const string& id) {
    lock<shared_mutex> lk(mutex_);
    sessions_.erase(id);
}

bool memory_session_store::exists(const string& id) const {
    shared_lock<shared_mutex> lk(mutex_);
    auto it = sessions_.find(id);
    return it != sessions_.end() && it->second.is_valid();
}

void memory_session_store::cleanup() {
    lock<shared_mutex> lk(mutex_);
    for (auto it = sessions_.begin(); it != sessions_.end();) {
        if (!it->second.is_valid() || it->second.expired()) {
            it = sessions_.erase(it);
        } else {
            ++it;
        }
    }
}

size_t memory_session_store::count() const {
    shared_lock<shared_mutex> lk(mutex_);
    return sessions_.size();
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
