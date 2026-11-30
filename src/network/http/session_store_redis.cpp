#include <NeForce/network/http/session_store_redis.hpp>
#include <NeForce/network/util/url.hpp>
#ifdef NEFORCE_SUPPORT_HIREDIS
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    string serialize(const http_session& session) {
        const auto snapshot = session.data_snapshot();
        string result;
        // Metadata header keeps idle/absolute timeout and invalidation state across process restarts;
        // data pairs follow the final '|'.
        result += session.create_time.to_RFC3339();
        result += '|';
        result += session.last_access.to_RFC3339();
        result += '|';
        result += _NEFORCE to_string(session.max_age.count());
        result += '|';
        result += session.invalidated ? '1' : '0';
        result += '|';
        result += session.is_new ? '1' : '0';
        result += '|';
        for (const auto& pair: snapshot) {
            if (!result.empty()) {
                result += '&';
            }
            result += url::encode(pair.first.view()) + '=' + url::encode(pair.second.view());
        }
        return result;
    }

    optional<http_session> deserialize(const string& id, const string_view data) {
        http_session session;
        session.id = id;
        session.is_new = false;

        string_view payload = data;
        const size_t m1 = payload.find('|');
        if (m1 == string_view::npos) {
            return none;
        }
        const size_t m2 = payload.find('|', m1 + 1);
        const size_t m3 = m2 == string_view::npos ? string_view::npos : payload.find('|', m2 + 1);
        const size_t m4 = m3 == string_view::npos ? string_view::npos : payload.find('|', m3 + 1);
        const size_t m5 = m4 == string_view::npos ? string_view::npos : payload.find('|', m4 + 1);
        if (m5 == string_view::npos) {
            return none;
        }
        try {
            session.create_time = datetime::parse_RFC3339(payload.head(m1));
            session.last_access = datetime::parse_RFC3339(payload.view(m1 + 1, m2 - m1 - 1));
            session.max_age = seconds{integer32::parse(payload.view(m2 + 1, m3 - m2 - 1)).value()};
            session.invalidated = payload.view(m3 + 1, m4 - m3 - 1) == "1";
            session.is_new = payload.view(m4 + 1, m5 - m4 - 1) == "1";
        } catch (...) {
            return none;
        }
        payload = payload.tail(m5 + 1);

        size_t pos = 0;
        while (pos < payload.length()) {
            const size_t eq = payload.find('=', pos);
            if (eq == string_view::npos) {
                break;
            }
            size_t amp = payload.find('&', eq + 1);
            if (amp == string_view::npos) {
                amp = payload.length();
            }
            auto key = url::decode(payload.view(pos, eq - pos));
            auto val = url::decode(payload.view(eq + 1, amp - eq - 1));
            if (key && val) {
                session.data[string(key->view())] = string(val->view());
            }
            pos = amp + 1;
        }
        return session;
    }
} // namespace


optional<http_session> redis_session_store::load(const string& id) {
    const string key = prefix_ + id;
    const auto result = conn_->get(key);
    if (!result || result->empty()) {
        return none;
    }
    auto session = deserialize(id, result->value());
    if (!session) {
        conn_->del(key);
        return none;
    }
    if (session->invalidated || session->expired()) {
        conn_->del(key);
        return none;
    }
    // Sliding expiration: reading a live session refreshes its Redis TTL.
    const auto ttl = session->max_age.count() > 0 ? session->max_age.count() : 1800;
    conn_->expire(key, static_cast<int>(ttl));
    return session;
}

void redis_session_store::save(const http_session& session) {
    const string key = prefix_ + session.session_id();
    const string data = serialize(session);
    const auto ttl = session.max_age.count() > 0 ? session.max_age.count() : 1800;
    conn_->setex(key, data, static_cast<int>(ttl));
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
