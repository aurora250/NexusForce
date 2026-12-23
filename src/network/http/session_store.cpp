#include <NeForce/network/http/session_store.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

void session_store::set_event_handler(session_event_handler handler) {
    lock<mutex> lk(event_mutex_);
    event_handler_ = move(handler);
}

session_event_handler session_store::event_handler() const {
    lock<mutex> lk(event_mutex_);
    return event_handler_;
}

void session_store::emit_event(const session_event_type type, const string& session_id, const string& reason) const {
    session_event_handler handler;
    {
        lock<mutex> lk(event_mutex_);
        handler = event_handler_;
    }
    if (!handler) {
        return;
    }
    session_event event;
    event.type = type;
    event.session_id = session_id;
    event.timestamp = datetime::now();
    event.reason = reason;
    try {
        handler(event);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // A throwing handler must never break session bookkeeping.
    }
}

memory_session_store::memory_session_store() = default;

optional<http_session> memory_session_store::load(const string& id) {
    optional<http_session> result;
    {
        shared_lock<shared_mutex> lk(mutex_);
        const auto it = sessions_.find(id);
        if (it != sessions_.end() && it->second.is_valid()) {
            result = optional<http_session>{it->second.clone()};
        }
    }
    if (result) {
        emit_event(session_event_type::loaded, id);
    }
    return result;
}

void memory_session_store::save(const http_session& session) {
    auto copy = session.clone();
    const string id = copy.id;
    bool created = false;
    {
        lock<shared_mutex> lk(mutex_);
        created = sessions_.find(id) == sessions_.end();
        sessions_[id] = move(copy);
    }
    emit_event(created ? session_event_type::created : session_event_type::saved, id);
}

void memory_session_store::remove(const string& id) {
    bool erased = false;
    {
        lock<shared_mutex> lk(mutex_);
        erased = sessions_.erase(id) > 0;
    }
    if (erased) {
        emit_event(session_event_type::removed, id);
    }
}

string memory_session_store::regenerate(const string& old_id, http_session& session) {
    if (old_id.empty()) {
        return {};
    }
    string new_id;
    {
        lock<shared_mutex> lk(mutex_);
        const auto it = sessions_.find(old_id);
        if (it == sessions_.end()) {
            return {};
        }
        sessions_.erase(it);
        string candidate = http_session::generate_id();
        while (sessions_.find(candidate) != sessions_.end()) {
            candidate = http_session::generate_id();
        }
        new_id = candidate;
        session.id = new_id;
        session.is_new = true;
        session.last_access = datetime::now();
        sessions_[new_id] = session.clone();
    }
    emit_event(session_event_type::removed, old_id, "rotated");
    emit_event(session_event_type::created, new_id, "rotated");
    return new_id;
}

bool memory_session_store::exists(const string& id) const {
    shared_lock<shared_mutex> lk(mutex_);
    auto it = sessions_.find(id);
    return it != sessions_.end() && it->second.is_valid();
}

void memory_session_store::cleanup() {
    vector<session_event_type> types;
    vector<string> ids;
    vector<string> reasons;
    {
        lock<shared_mutex> lk(mutex_);
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            if (it->second.expired()) {
                types.push_back(session_event_type::expired);
                ids.push_back(it->first);
                reasons.push_back("expired");
                it = sessions_.erase(it);
            } else if (!it->second.is_valid()) {
                types.push_back(session_event_type::invalidated);
                ids.push_back(it->first);
                reasons.push_back("invalidated");
                it = sessions_.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (size_t i = 0; i < ids.size(); ++i) {
        emit_event(types[i], ids[i], reasons[i]);
    }
}

size_t memory_session_store::count() const {
    shared_lock<shared_mutex> lk(mutex_);
    return sessions_.size();
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
