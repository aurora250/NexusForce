#ifndef NEFORCE_NETWORK_HTTP_SESSION_STORE_HPP__
#define NEFORCE_NETWORK_HTTP_SESSION_STORE_HPP__

/**
 * @file session_store.hpp
 * @brief 可插拔会话存储抽象层
 */

#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/sync/shared_mutex.hpp"
#include "NeForce/core/time/datetime.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/http/http_session.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @brief 会话存储后端异常
 *
 * 后端传输失败、命令错误或超时时抛出，用于将会话存储故障与缓存未命中区分开。
 */
NEFORCE_ERROR_BUILD_FINAL_CLASS(session_store_exception, value_exception, "Session store backend operation failed.")

/** @} */ // Exceptions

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
 * @enum session_event_type
 * @brief 会话生命周期事件类型
 */
enum class session_event_type : uint8_t {
    created,     ///< 会话被创建
    loaded,      ///< 会话被读取/命中
    saved,       ///< 会话被保存
    removed,     ///< 会话被显式删除
    expired,     ///< 会话因过期被清理
    invalidated, ///< 会话因失效或格式非法被清理
    save_failed  ///< 会话保存失败
};

/**
 * @struct session_event
 * @brief 会话生命周期事件
 */
struct NEFORCE_API session_event {
    session_event_type type{session_event_type::created}; ///< 事件类型
    string session_id;                                    ///< 会话 ID
    datetime timestamp{datetime::now()};                  ///< 事件发生时间
    string reason;                                        ///< 事件原因
};

/**
 * @brief 会话事件回调
 * @param event 会话事件
 */
using session_event_handler = function<void(const session_event& event)>;


/**
 * @class session_store
 * @brief 会话存储抽象接口
 *
 * 所有会话存储后端必须实现此接口。
 */
class NEFORCE_API session_store {
public:
    virtual ~session_store() = default;

    /**
     * @brief 读取会话
     * @param id 会话 ID
     * @return 命中且有效返回会话副本
     */
    virtual optional<http_session> load(const string& id) = 0;

    /**
     * @brief 保存会话
     * @param session 会话
     */
    virtual void save(const http_session& session) = 0;

    /**
     * @brief 删除会话
     * @param id 会话 ID
     */
    virtual void remove(const string& id) = 0;

    /**
     * @brief 原子轮换会话 ID
     * @param old_id 旧会话 ID
     * @param session 会话对象，成功时更新为新 ID 并置 is_new=true
     * @return 成功返回新会话 ID，失败或旧会话不存在返回空字符串
     * @note 成功时必须已删除旧 ID 记录并以新 ID 保存会话，失败时旧记录应保持可读
     */
    virtual string regenerate(const string& old_id, http_session& session) = 0;

    /**
     * @brief 检查会话是否存在
     * @param id 会话 ID
     * @return 存在且有效返回 true
     */
    NEFORCE_NODISCARD virtual bool exists(const string& id) const = 0;

    /**
     * @brief 清理过期或失效的会话
     */
    virtual void cleanup() = 0;

    /**
     * @brief 获取会话数量
     * @return 会话数量
     */
    NEFORCE_NODISCARD virtual size_t count() const = 0;

    /**
     * @brief 设置会话事件回调
     * @param handler 回调，为空表示关闭事件通知
     */
    void set_event_handler(session_event_handler handler);

    /**
     * @brief 获取当前会话事件回调的副本
     * @return 回调副本，未设置时为空
     */
    NEFORCE_NODISCARD session_event_handler event_handler() const;

protected:
    void emit_event(session_event_type type, const string& session_id, const string& reason = {}) const;

private:
    mutable mutex event_mutex_;           ///< 保护事件回调
    session_event_handler event_handler_; ///< 会话事件回调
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
    string regenerate(const string& old_id, http_session& session) override;

    bool exists(const string& id) const override;
    void cleanup() override;
    size_t count() const override;
};

/** @} */ // HTTPSession

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_SESSION_STORE_HPP__
