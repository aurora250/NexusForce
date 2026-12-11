#ifndef NEFORCE_NETWORK_SSL_SSL_SESSION_CACHE_HPP__
#define NEFORCE_NETWORK_SSL_SSL_SESSION_CACHE_HPP__

/**
 * @file ssl_session_cache.hpp
 * @brief TLS 会话票据缓存
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__

// TODO: impl class ssl_session instead of using raw void*

/**
 * @class ssl_session_cache
 * @brief 跨连接复用 TLS 会话
 * @note TLS 1.3 的 session ticket 在服务端默认按单次使用处理，多个并发连接不能共享同一张票据
 */
class NEFORCE_API ssl_session_cache {
public:
    /**
     * @class session_handle
     * @brief 裸会话句柄的 RAII 所有权包装
     */
    class NEFORCE_API session_handle {
    private:
        void* session_{nullptr}; ///< 会话句柄

    public:
        /**
         * @brief 构造空句柄
         */
        session_handle() noexcept = default;

        /**
         * @brief 接管一个裸会话句柄
         * @param session 句柄
         */
        explicit session_handle(void* session) noexcept;

        /**
         * @brief 析构时释放句柄
         */
        ~session_handle();

        session_handle(const session_handle&) = delete;
        session_handle& operator=(const session_handle&) = delete;

        session_handle(session_handle&& other) noexcept;
        session_handle& operator=(session_handle&& other) noexcept;

        /**
         * @brief 释放当前句柄
         */
        void reset() noexcept;

        /**
         * @brief 获取裸句柄但保留所有权
         * @return 不透明会话句柄
         */
        NEFORCE_NODISCARD void* get() const noexcept;

        /**
         * @brief 放弃所有权并返回裸句柄
         * @return 不透明会话句柄，调用方负责释放
         */
        NEFORCE_NODISCARD void* release() noexcept;

        /**
         * @brief 检查是否持有句柄
         */
        explicit operator bool() const noexcept;
    };

    struct stats {
        uint64_t hits{0};    ///< 成功取出的票据数
        uint64_t misses{0};  ///< 未命中次数
        uint64_t stored{0};  ///< 写入的票据数
        uint64_t evicted{0}; ///< 因达到端点上限而淘汰的票据数
        uint64_t expired{0}; ///< 因过期而清理的票据数
    };

private:
    mutable mutex mutex_;
    flat_unordered_map<string, vector<void*>> sessions_;
    mutable atomic<uint64_t> hits_{0};
    mutable atomic<uint64_t> misses_{0};
    mutable atomic<uint64_t> stored_{0};
    mutable atomic<uint64_t> evicted_{0};
    mutable atomic<uint64_t> expired_{0};

    NEFORCE_NODISCARD void* take(const string& host, ports port);
    void purge_expired_locked(vector<void*>& slot);

public:
    ssl_session_cache() = default;
    ~ssl_session_cache();

    ssl_session_cache(const ssl_session_cache&) = delete;
    ssl_session_cache& operator=(const ssl_session_cache&) = delete;
    ssl_session_cache(ssl_session_cache&&) = delete;
    ssl_session_cache& operator=(ssl_session_cache&&) = delete;

    /**
     * @brief 取出并移除一张会话的独立引用
     * @param host 主机名
     * @param port 端口
     * @return 会话指针，未命中返回 nullptr
     */
    NEFORCE_NODISCARD void* acquire(const string& host, ports port);

    /**
     * @brief 取出并移除一张会话的 RAII 句柄
     * @param host 主机名
     * @param port 端口
     * @return 会话句柄，未命中返回空句柄
     */
    NEFORCE_NODISCARD session_handle acquire_handle(const string& host, ports port);

    /**
     * @brief 保存会话
     * @param host 主机名
     * @param port 端口
     * @param session 不透明会话指针，nullptr 被忽略
     */
    void store(const string& host, ports port, void* session);

    /**
     * @brief 保存会话并接管所有权
     * @param host 主机名
     * @param port 端口
     * @param session 会话句柄
     */
    void store(const string& host, ports port, session_handle session);

    /**
     * @brief 获取缓存统计
     * @return 当前累计命中、未命中、写入与淘汰计数
     */
    NEFORCE_NODISCARD stats get_stats() const noexcept;

    /**
     * @brief 清空所有缓存会话
     */
    void clear();
};

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_SSL_SESSION_CACHE_HPP__
