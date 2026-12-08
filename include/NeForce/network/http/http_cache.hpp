#ifndef NEFORCE_NETWORK_HTTP_HTTP_CACHE_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_CACHE_HPP__

/**
 * @file http_cache.hpp
 * @brief HTTP 响应缓存与缓存过滤器
 */

#include "NeForce/core/sync/shared_mutex.hpp"
#include "NeForce/network/http/filter/http_filter.hpp"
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
 * @class response_cache
 * @brief HTTP响应缓存
 *
 * 基于 method+URL 的响应缓存，
 * 支持 ETag、Cache-Control、Vary 变体、If-Modified-Since 与 If-None-Match/304。
 */
class NEFORCE_API response_cache {
public:
    /**
     * @struct cached_response
     * @brief 缓存的HTTP响应
     */
    struct cached_response {
        http_status status{http_status::ok};        ///< 状态码
        string status_message;                      ///< 状态消息
        flat_unordered_map<string, string> headers; ///< 响应头快照
        string body;                                ///< 响应正文
        string etag;                                ///< 自动生成的ETag
        datetime cached_at;                         ///< 缓存时间
        seconds max_age{60};                        ///< 有效时间
        string vary;                                ///< Vary 头
        bool must_revalidate{false};                ///< 过期后必须回源验证
    };

public:
    seconds default_max_age{60};   ///< 默认缓存时间
    size_t max_entries{10000};     ///< 最大缓存条目数
    byte_size max_body_size{1_MB}; ///< 最大缓存响应体大小

    response_cache() = default;

    /**
     * @brief 获取缓存的响应
     * @param key 缓存键
     * @return 缓存的响应，不存在返回none
     */
    optional<cached_response> get(const string& key);

    /**
     * @brief 存入缓存
     * @param key 缓存键
     * @param response 响应对象
     * @param max_age 有效时间，<=0 使用 default_max_age
     */
    void put(const string& key, const http_response& response, seconds max_age = -1_s);

    /**
     * @brief 按请求获取缓存
     * @param key 基础缓存键
     * @param request 请求对象，用于读取 Vary 指定的请求头
     * @return 缓存的响应，不存在或已过期返回none
     */
    optional<cached_response> get_variant(const string& key, const http_request& request);

    /**
     * @brief 按响应 Vary 头存入缓存变体
     * @param base_key 基础缓存键
     * @param request 请求对象，用于读取 Vary 指定的请求头
     * @param response 响应对象，其 Vary 头决定变体键
     * @param max_age 有效时间，<=0 使用 default_max_age
     * @note 响应含 `Vary: *` 时不缓存
     */
    void put_variant(const string& base_key, const http_request& request, const http_response& response,
                     seconds max_age = -1_s);

    /**
     * @brief 删除缓存条目
     */
    void remove(const string& key);

    /**
     * @brief 清理过期条目
     */
    void cleanup();

    /**
     * @brief 清空所有缓存
     */
    void clear();

    /**
     * @brief 缓存条目数
     */
    size_t size() const {
        shared_lock<shared_mutex> lk(mutex_);
        return entries_.size();
    }

    /**
     * @brief 生成ETag值
     */
    static string generate_etag(string_view body);

    /**
     * @brief 构建缓存键
     */
    static string build_key(const http_method& method, string_view url);

private:
    struct entry {
        cached_response response;
        uint64_t last_access_ms;
    };
    mutable shared_mutex mutex_;
    flat_unordered_map<string, entry> entries_;
    flat_unordered_map<string, string> vary_specs_;

    void evict_lru();
    void erase_variants_locked(const string& base_key);
    optional<cached_response> get_locked(const string& key);
    void put_locked(const string& key, cached_response&& cached);

    // TODO: Distributed cache backends — Redis/Memcached as shared cache store for multi-instance deployments
    // TODO: Cache statistics — hit_rate, miss_count, eviction_count, cache_size_bytes for monitoring
};

/**
 * @class cache_filter
 * @brief HTTP缓存过滤器
 *
 * 自动缓存 GET 请求的响应，处理If-None-Match和If-Modified-Since。
 */
class NEFORCE_API cache_filter final : public http_filter {
public:
    bool enabled{true};
    bool cache_only_get{true};

    cache_filter() = default;
    explicit cache_filter(response_cache* cache) :
    cache_(cache) {}

    void set_cache(response_cache* cache) { cache_ = cache; }

    bool pre_filter(http_request& request, http_response& response) override;
    void post_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& request, http_response& response) override {}
    NEFORCE_NODISCARD string name() const override { return "cache_filter"; }

private:
    response_cache* cache_{nullptr};
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_CACHE_HPP__
