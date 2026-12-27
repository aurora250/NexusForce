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

    /**
     * @struct cache_stats
     * @brief 响应缓存运行统计快照
     */
    struct cache_stats {
        size_t hits{0};         ///< 命中次数，包含变体命中
        size_t misses{0};       ///< 未命中次数，包含过期条目
        size_t variant_hits{0}; ///< 通过 Vary 变体命中的次数，计入 hits
        size_t evictions{0};    ///< 因容量上限被 LRU 淘汰的条目数
        size_t stale{0};        ///< 查找或清理时发现并移除的过期条目数
        size_t entries{0};      ///< 当前缓存条目数
        size_t bytes{0};        ///< 当前缓存正文总字节数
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
     * @brief 获取缓存运行统计快照
     */
    NEFORCE_NODISCARD cache_stats stats() const;

    /**
     * @brief 重置统计计数器
     */
    void reset_stats();

    /**
     * @brief 生成ETag值
     */
    static string generate_etag(string_view body);

    /**
     * @brief 构建缓存键
     */
    static string build_key(const http_method& method, string_view url);

    /**
     * @brief 构建包含 scheme 与 Host 的缓存键
     * @param method HTTP 方法
     * @param scheme URL scheme
     * @param host Host 头值，为空时退化为仅 method+url
     * @param url 请求目标
     * @return 缓存键
     */
    static string build_key(const http_method& method, string_view scheme, string_view host, string_view url);

private:
    struct entry {
        cached_response response;
        milliseconds last_access;
    };
    mutable shared_mutex mutex_;
    flat_unordered_map<string, entry> entries_;
    flat_unordered_map<string, string> vary_specs_;
    size_t hits_{0};
    size_t misses_{0};
    size_t variant_hits_{0};
    size_t evictions_{0};
    size_t stale_{0};

    void evict_lru();
    void erase_variants_locked(const string& base_key);
    optional<cached_response> get_locked(const string& key);
    void put_locked(const string& key, cached_response&& cached);
};


/**
 * @class redis_cache_store
 * @brief Redis 共享响应缓存
 */
class redis_cache_store;

/**
 * @struct cache_filter_shared_stats
 * @brief 共享缓存统计快照
 */
struct cache_filter_shared_stats {
    size_t hits{0};      ///< 共享缓存命中次数
    size_t misses{0};    ///< 共享缓存未命中次数
    size_t errors{0};    ///< 共享缓存传输/解析错误次数
    size_t writes{0};    ///< 写入共享缓存成功次数
    size_t redirects{0}; ///< MOVED/ASK 重定向次数
};

/**
 * @class cache_filter
 * @brief HTTP缓存过滤器
 *
 * 自动缓存 GET 请求的响应，处理If-None-Match和If-Modified-Since。
 * 可选绑定 `redis_cache_store` 作为跨实例共享缓存。
 */
class NEFORCE_API cache_filter final : public http_filter {
private:
    response_cache* cache_{nullptr};
    redis_cache_store* shared_cache_{nullptr};

public:
    bool enabled{true};
    bool cache_only_get{true};
    bool cache_with_cookies{false};

public:
    cache_filter() = default;

    explicit cache_filter(response_cache* cache) :
    cache_(cache) {}

    void set_cache(response_cache* cache) { cache_ = cache; }

    /**
     * @brief 设置共享缓存后端
     * @param cache Redis 共享缓存，nullptr 表示禁用共享缓存
     * @note 设置后 pre_filter 先查共享缓存，未命中再查本地变体缓存
     *
     * post_filter 同时写入本地与共享缓存。
     */
    void set_shared_cache(redis_cache_store* cache) { shared_cache_ = cache; }

    /**
     * @brief 获取共享缓存后端
     */
    NEFORCE_NODISCARD redis_cache_store* shared_cache() const noexcept { return shared_cache_; }

    /**
     * @brief 获取共享缓存统计快照
     * @return 共享缓存统计，未绑定共享缓存时返回全零
     */
    NEFORCE_NODISCARD cache_filter_shared_stats shared_stats() const;

    /**
     * @brief 读取底层缓存统计
     * @return 缓存统计快照，未绑定缓存时返回全零快照
     */
    NEFORCE_NODISCARD response_cache::cache_stats stats() const;

    bool pre_filter(http_request& request, http_response& response) override;
    void post_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& request, http_response& response) override {}
    NEFORCE_NODISCARD string name() const override { return "cache_filter"; }
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_CACHE_HPP__
