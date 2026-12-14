#ifndef NEFORCE_NETWORK_HTTP_REDIS_CACHE_HPP__
#define NEFORCE_NETWORK_HTTP_REDIS_CACHE_HPP__

/**
 * @file redis_cache.hpp
 * @brief 基于 Redis 的 HTTP 共享响应缓存
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/network/http/http_cache.hpp"
#include "NeForce/network/http/session_store_redis.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTPFilter HTTP 过滤器
 * @{
 */

/**
 * @struct redis_cache_options
 * @brief Redis 共享缓存选项
 */
struct NEFORCE_API redis_cache_options {
    string key_prefix{"httpcache:"}; ///< Redis key 前缀
    seconds default_ttl{60};         ///< 未显式指定 TTL 时的默认有效期
    size_t redirect_retries{3};      ///< MOVED/ASK 最大重试次数
};

/**
 * @struct redis_cache_stats
 * @brief Redis 共享缓存统计快照
 */
struct NEFORCE_API redis_cache_stats {
    size_t hits{0};      ///< 命中次数
    size_t misses{0};    ///< 未命中次数
    size_t errors{0};    ///< 传输失败或反序列化失败次数
    size_t writes{0};    ///< 写入成功次数
    size_t redirects{0}; ///< MOVED/ASK 重定向次数
};


/**
 * @class redis_cache_store
 * @brief Redis 共享响应缓存
 *
 * 使用 GET/SETEX/DEL 存取长度前缀二进制序列化结果。
 * 支持 MOVED/ASK 重定向重试，传输失败返回空/失败并计入统计。
 *
 * @note 该存储不处理 `Vary` 变体，变体缓存应使用本地 `response_cache`
 */
class NEFORCE_API redis_cache_store {
public:
    /**
     * @brief 使用已有传输构造
     * @param transport Redis 传输
     * @param options 缓存选项
     * @param factory 重定向时使用的传输工厂
     */
    explicit redis_cache_store(shared_ptr<redis_transport> transport, redis_cache_options options = {},
                               redis_transport_factory factory = {});

    /**
     * @brief 使用节点地址构造
     * @param endpoint Redis 节点
     * @param options 缓存选项
     */
    explicit redis_cache_store(redis_endpoint endpoint, redis_cache_options options = {});

    /**
     * @brief 替换 Redis 传输
     * @param transport 新传输，可为空
     */
    void set_transport(shared_ptr<redis_transport> transport);

    /**
     * @brief 设置重定向传输工厂
     * @param factory 工厂，空表示使用 `redis_make_transport`
     */
    void set_transport_factory(redis_transport_factory factory);

    /**
     * @brief 读取缓存
     * @param key 基础缓存键
     * @return 命中且未过期返回响应，未命中、过期或传输失败返回空
     */
    NEFORCE_NODISCARD optional<response_cache::cached_response> get(const string& key);

    /**
     * @brief 写入缓存
     * @param key 基础缓存键
     * @param response 缓存响应
     * @param ttl 有效期，<=0 使用 options.default_ttl
     * @return 写入成功返回 true
     */
    bool put(const string& key, const response_cache::cached_response& response, seconds ttl = -1_s);

    /**
     * @brief 删除缓存
     * @param key 基础缓存键
     * @return 删除命令执行成功返回 true
     */
    bool remove(const string& key);

    /**
     * @brief 获取默认 TTL
     */
    NEFORCE_NODISCARD seconds default_ttl() const noexcept;

    /**
     * @brief 获取统计快照
     */
    NEFORCE_NODISCARD redis_cache_stats stats() const;

    /**
     * @brief 序列化缓存响应
     * @param response 缓存响应
     * @return 长度前缀二进制数据
     */
    NEFORCE_NODISCARD static string serialize_response(const response_cache::cached_response& response);

    /**
     * @brief 反序列化缓存响应
     * @param payload 序列化数据
     * @return 成功返回响应，格式非法返回空
     */
    NEFORCE_NODISCARD static optional<response_cache::cached_response> deserialize_response(string_view payload);

private:
    mutable mutex mutex_;
    shared_ptr<redis_transport> transport_;
    redis_transport_factory factory_;
    redis_cache_options options_;
    mutable atomic<size_t> hits_{0};
    mutable atomic<size_t> misses_{0};
    mutable atomic<size_t> errors_{0};
    mutable atomic<size_t> writes_{0};
    mutable atomic<size_t> redirects_{0};

    NEFORCE_NODISCARD redis_reply execute(const vector<string>& args);
    NEFORCE_NODISCARD shared_ptr<redis_transport> make_redirect_transport(const redis_endpoint& endpoint,
                                                                          const redis_endpoint& current);
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_REDIS_CACHE_HPP__
