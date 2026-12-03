#ifndef NEFORCE_NETWORK_DNS_DNS_CACHE_HPP__
#define NEFORCE_NETWORK_DNS_DNS_CACHE_HPP__

/**
 * @file dns_cache.hpp
 * @brief DNS 查询结果缓存
 *
 * 主要功能：
 * - 容量受限的 LRU 淘汰
 * - 条目级 TTL 与全局 TTL 上限
 * - 过期条目在 serve_stale 窗口内可继续返回并给出陈旧标记
 * - 剩余 TTL 低于阈值时标记需要预取
 * - 按 EDNS Client Subnet 作用域的保守隔离
 * - 线程安全
 *
 * @section dns_cache_standards 对齐的国际标准
 * - **IETF RFC 1034 §7.2 / RFC 1035 §7.2**：DNS 缓存与 TTL 语义
 *   https://www.rfc-editor.org/rfc/rfc1034.html
 * - **IETF RFC 8767**：服务陈旧数据以提升解析可用性
 *   https://www.rfc-editor.org/rfc/rfc8767.html
 * - **IETF RFC 7871**：EDNS Client Subnet
 *   https://www.rfc-editor.org/rfc/rfc7871.html
 */

#include "NeForce/core/container/lru_cache.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/time/clocks.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/network/dns/dns_message.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

/**
 * @addtogroup DNS DNS
 * @{
 */

/**
 * @struct dns_cache_config
 * @brief DNS 缓存配置
 */
struct dns_cache_config {
    byte_size capacity{1_KB};         ///< 缓存容量，必须大于 0
    seconds max_ttl{86400};        ///< 单个条目允许的最大 TTL，0 表示不限制
    seconds serve_stale{0};        ///< 过期后仍可返回的陈旧窗口，0 表示禁用
    seconds prefetch_threshold{0}; ///< 剩余 TTL 低于该值时标记需要预取，0 表示禁用
    bool enabled{true};            ///< 是否启用缓存
};

/**
 * @struct dns_cache_stats
 * @brief DNS 缓存统计计数
 */
struct dns_cache_stats {
    uint64_t hits{0};              ///< 新鲜命中次数
    uint64_t misses{0};            ///< 未命中次数
    uint64_t stale_hits{0};        ///< 陈旧命中次数
    uint64_t prefetch_requests{0}; ///< 触发预取标记的次数
    uint64_t inserts{0};           ///< 成功写入次数
    uint64_t evictions{0};         ///< 因容量限制被淘汰的次数
    uint64_t invalidations{0};     ///< 显式失效次数
};

/**
 * @class dns_cache
 * @brief DNS 查询结果缓存
 *
 * 将查询键映射到 dns_query_result，并为每个条目记录
 * 写入时间、生效 TTL 与可选的 ECS 作用域。
 *
 * @note ECS 隔离采用精确作用域键策略，不同 scope 生成不同键，上层可通过 ecs_scope() 取回条目作用域并重建作用域键
 * @warning serve_stale 会返回过期数据，调用方应结合 stale 标记决定是否刷新
 */
class NEFORCE_API dns_cache {
public:
    using key_type = string; ///< 缓存键类型

private:
    /**
     * @struct entry
     * @brief 缓存条目内部结构
     */
    struct entry {
        dns_query_result result;              ///< 查询结果
        steady_clock::time_point inserted_at; ///< 写入时间
        seconds ttl{0};                       ///< 生效 TTL
        string ecs_scope;                     ///< ECS 作用域，空表示未指定
    };

    using cache_type = lru_cache<key_type, entry>; ///< 底层 LRU 缓存类型

    dns_cache_config config_;  ///< 缓存配置
    mutable cache_type cache_; ///< 底层 LRU 缓存
    mutable mutex mutex_;      ///< 保护缓存与统计
    dns_cache_stats stats_;    ///< 命中与写入统计

public:
    /**
     * @brief 构造函数
     * @param config 缓存配置
     * @throws value_exception 配置项非法时抛出
     */
    explicit dns_cache(dns_cache_config config = {});

    dns_cache(const dns_cache&) = delete;
    dns_cache& operator=(const dns_cache&) = delete;
    dns_cache(dns_cache&&) = delete;
    dns_cache& operator=(dns_cache&&) = delete;

    /**
     * @brief 写入/更新缓存条目
     * @param key 缓存键
     * @param result 查询结果
     * @param ttl 条目生存时间，不得为负数
     * @param ecs_scope ECS 作用域
     * @throws value_exception ttl 为负数时抛出
     */
    void put(const string& key, const dns_query_result& result, seconds ttl, const string& ecs_scope = {});

    /**
     * @brief 读取缓存条目
     * @param key 缓存键
     * @param allow_stale 是否允许在陈旧窗口内返回过期条目
     * @param stale 命中陈旧条目时置为 true
     * @return 命中的查询结果，未命中或不允许陈旧返回时为空
     */
    NEFORCE_NODISCARD optional<dns_query_result> get(const string& key, bool allow_stale = false,
                                                     bool* stale = nullptr);

    /**
     * @brief 使指定键失效
     * @param key 缓存键
     * @return 条目存在并被删除时返回 true
     */
    bool invalidate(const string& key);

    /**
     * @brief 清空全部缓存条目
     * @note 不清零累计统计计数
     */
    void clear() noexcept;

    /**
     * @brief 获取当前缓存条目数
     * @return 缓存条目数量
     */
    NEFORCE_NODISCARD size_t size() const noexcept;

    /**
     * @brief 获取缓存容量
     * @return 配置的容量上限
     */
    NEFORCE_NODISCARD byte_size capacity() const noexcept;

    /**
     * @brief 获取统计计数快照
     * @return 统计计数副本
     */
    NEFORCE_NODISCARD dns_cache_stats stats() const noexcept;

    /**
     * @brief 获取当前需要预取的键列表
     * @return 剩余 TTL 低于预取阈值或处于陈旧窗口内的键
     */
    NEFORCE_NODISCARD vector<string> keys_needing_prefetch() const;

    /**
     * @brief 检查指定键是否需要预取
     * @param key 缓存键
     * @return 条目存在且剩余 TTL 低于预取阈值或处于陈旧窗口时返回 true
     */
    NEFORCE_NODISCARD bool needs_prefetch(const string& key) const;

    /**
     * @brief 获取条目存储的 ECS 作用域
     * @param key 缓存键
     * @return 条目存在时返回其作用域，未指定作用域时返回空字符串
     */
    NEFORCE_NODISCARD optional<string> ecs_scope(const string& key) const;

    /**
     * @brief 构造带 ECS 作用域的保守缓存键
     * @param key 基础查询键
     * @param ecs_scope ECS 作用域，为空时原样返回基础键
     * @return 作用域隔离后的缓存键
     * @note 不同作用域生成不同键，同一基础键的不同作用域不会互相命中
     */
    static string make_key(string_view key, string_view ecs_scope);

    /**
     * @brief 检查缓存是否启用
     * @return 启用返回 true
     */
    NEFORCE_NODISCARD bool enabled() const noexcept;

    /**
     * @brief 启用或禁用缓存
     * @param enable 是否启用
     * @note 禁用时已有条目保留但不可读取，重新启用后仍按原 TTL 判断
     */
    void set_enabled(bool enable) noexcept;
};

/** @} */ // DNS

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_DNS_DNS_CACHE_HPP__
