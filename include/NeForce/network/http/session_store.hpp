#ifndef NEFORCE_NETWORK_HTTP_SESSION_STORE_HPP__
#define NEFORCE_NETWORK_HTTP_SESSION_STORE_HPP__

/**
 * @file session_store.hpp
 * @brief 可插拔会话存储抽象层
 */

#include "NeForce/core/sync/shared_mutex.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/http/http_session.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTPSession Session
 * @{
 */

/**
 * @class session_store
 * @brief 会话存储抽象接口
 *
 * 所有会话存储后端必须实现此接口。
 */
class session_store {
public:
    virtual ~session_store() = default;

    virtual optional<http_session> load(const string& id) = 0;
    virtual void save(const http_session& session) = 0;
    virtual void remove(const string& id) = 0;
    NEFORCE_NODISCARD virtual bool exists(const string& id) const = 0;
    virtual void cleanup() = 0;
    NEFORCE_NODISCARD virtual size_t count() const = 0;

    // TODO: Session event callbacks — on_create / on_destroy / on_expire hooks for audit logging and cleanup actions
    // TODO: JDBC session store — database-backed session persistence for relational DBs (MySQL, PostgreSQL, SQLite)
    // TODO: MongoDB session store — document-based session storage for MongoDB deployments
};

/**
 * @class memory_session_store
 * @brief 基于内存的会话存储实现
 */
class NEFORCE_API memory_session_store final : public session_store {
private:
    mutable shared_mutex mutex_;
    flat_unordered_map<string, http_session> sessions_;

public:
    memory_session_store();

    optional<http_session> load(const string& id) override;
    void save(const http_session& session) override;
    void remove(const string& id) override;

    bool exists(const string& id) const override;
    void cleanup() override;
    size_t count() const override;
};

/** @} */ // HTTPSession

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_SESSION_STORE_HPP__
