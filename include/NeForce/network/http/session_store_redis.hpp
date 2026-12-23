#ifndef NEFORCE_NETWORK_HTTP_SESSION_STORE_REDIS_HPP__
#define NEFORCE_NETWORK_HTTP_SESSION_STORE_REDIS_HPP__

/**
 * @file session_store_redis.hpp
 * @brief Redis 会话存储与 HA 路由
 */

#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/network/http/session_store.hpp"
#include "NeForce/network/util/ports.hpp"
#ifdef NEFORCE_SUPPORT_HIREDIS
#    include "NeForce/db/redis/redis_connect.hpp"
#endif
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
 * @struct redis_endpoint
 * @brief Redis 节点地址
 */
struct NEFORCE_API redis_endpoint {
    string host;              ///< 主机名或 IP
    ports port{ports::redis}; ///< 端口
    string password;          ///< 认证密码，可为空

    redis_endpoint();

    /**
     * @brief 构造节点地址
     * @param host 主机名或 IP
     * @param port 端口
     * @param password 认证密码
     */
    redis_endpoint(string host, ports port, string password = {});
};

/**
 * @enum redis_reply_type
 * @brief Redis 响应类型
 */
enum class redis_reply_type : uint8_t {
    nil,            ///< 空响应或传输失败
    status,         ///< 状态字符串（+OK）
    error,          ///< 错误字符串（-ERR/MOVED/ASK）
    integer_value,  ///< 整数（:1）
    string_value,   ///< 批量字符串（$...）
    array,          ///< 数组（*...）
    transport_error ///< 连接/传输失败
};


/**
 * @struct redis_reply
 * @brief 与传输层解耦的最小 Redis 响应
 */
struct NEFORCE_API redis_reply {
    redis_reply_type type{redis_reply_type::nil}; ///< 响应类型
    string text;                                  ///< 状态/错误/字符串内容
    int64_t number{0};                            ///< 整数
    vector<shared_ptr<redis_reply>> elements;     ///< 数组元素

    /**
     * @brief 构造状态响应
     * @param value 状态字符串
     * @return 响应对象
     */
    NEFORCE_NODISCARD static redis_reply make_status(string value);

    /**
     * @brief 构造错误响应
     * @param value 错误字符串
     * @return 响应对象
     */
    NEFORCE_NODISCARD static redis_reply make_error(string value);

    /**
     * @brief 构造传输失败响应
     * @param value 错误字符串
     * @return 响应对象
     */
    NEFORCE_NODISCARD static redis_reply make_transport_failure(string value);

    /**
     * @brief 构造整数响应
     * @param value 整数
     * @return 响应对象
     */
    NEFORCE_NODISCARD static redis_reply make_integer(int64_t value);

    /**
     * @brief 构造字符串响应
     * @param value 字符串值
     * @return 响应对象
     */
    NEFORCE_NODISCARD static redis_reply make_string(string value);

    /**
     * @brief 构造数组响应
     * @param value 数组元素
     * @return 响应对象
     */
    NEFORCE_NODISCARD static redis_reply make_array(vector<redis_reply> value);

    /**
     * @brief 获取数组元素数量
     */
    NEFORCE_NODISCARD size_t element_count() const noexcept;

    /**
     * @brief 获取数组元素
     * @param index 下标
     * @return 元素引用
     */
    NEFORCE_NODISCARD const redis_reply& element(size_t index) const noexcept;

    /**
     * @brief 是否为错误响应
     */
    NEFORCE_NODISCARD bool is_error() const noexcept { return type == redis_reply_type::error; }

    /**
     * @brief 是否为传输失败（nil）
     */
    NEFORCE_NODISCARD bool is_transport_failure() const noexcept { return type == redis_reply_type::transport_error; }
};


/**
 * @class redis_transport
 * @brief Redis 连接传输接口
 */
class NEFORCE_API redis_transport {
public:
    virtual ~redis_transport() = default;

    /**
     * @brief 获取目标地址
     */
    NEFORCE_NODISCARD virtual const redis_endpoint& endpoint() const noexcept = 0;

    /**
     * @brief 建立连接
     * @param error 失败原因
     * @return 成功返回 true
     */
    virtual bool connect(string& error) = 0;

    /**
     * @brief 断开连接
     */
    virtual void disconnect() noexcept = 0;

    /**
     * @brief 连接是否可用
     */
    NEFORCE_NODISCARD virtual bool connected() const noexcept = 0;

    /**
     * @brief 执行命令
     * @param args 参数列表，`args[0]` 为命令名
     * @return 最小响应对象，返回 `nil` 表示连接/传输失败
     */
    virtual redis_reply execute(const vector<string>& args) = 0;
};


/**
 * @brief 根据节点地址创建传输对象
 * @param endpoint 节点地址
 * @return 连接传输接口
 */
using redis_transport_factory = function<shared_ptr<redis_transport>(const redis_endpoint& endpoint)>;

/**
 * @enum redis_topology_mode
 * @brief Redis 高可用拓扑模式
 */
enum class redis_topology_mode : uint8_t {
    cluster, ///< Redis Cluster（MOVED/ASK + 槽位缓存）
    sentinel ///< Redis Sentinel（查询主节点并重连）
};

/**
 * @struct redis_session_options
 * @brief Redis 会话存储拓扑选项
 */
struct NEFORCE_API redis_session_options {
    redis_topology_mode mode{redis_topology_mode::cluster}; ///< 拓扑模式
    string sentinel_master;                                 ///< Sentinel 主节点名称
    string key_prefix{"session:"};                          ///< 会话键前缀
    size_t max_redirects{5};                                ///< 最大重定向/重试次数
    size_t scan_count{100};                                 ///< SCAN 每次建议返回数量
};

/**
 * @struct redis_redirect
 * @brief MOVED/ASK 重定向解析结果
 */
struct NEFORCE_API redis_redirect {
    bool ask{false};         ///< true 表示 ASK，false 表示 MOVED
    uint16_t slot{0};        ///< 槽位
    redis_endpoint endpoint; ///< 目标节点
};

/**
 * @brief 计算 Redis Cluster 槽位
 * @param key 完整键或键中的 hash tag
 * @return 0-16383 的槽位
 */
NEFORCE_NODISCARD NEFORCE_API uint16_t redis_cluster_slot(string_view key) noexcept;

/**
 * @brief 解析 MOVED/ASK 错误
 * @param error_message Redis 错误字符串
 * @return 解析成功返回重定向信息
 */
NEFORCE_NODISCARD NEFORCE_API optional<redis_redirect> redis_parse_redirect(string_view error_message);

/**
 * @brief 创建默认 Redis 传输
 * @param endpoint 节点地址
 * @return hiredis 传输；未启用 hiredis 时返回空
 */
NEFORCE_NODISCARD NEFORCE_API shared_ptr<redis_transport> redis_make_transport(const redis_endpoint& endpoint);


/**
 * @class redis_session_store
 * @brief Redis 后端会话存储
 *
 * 支持单节点、Redis Cluster 与 Sentinel：
 * - Cluster 维护 slot→node 缓存，处理 MOVED/ASK（ASK 前发送 ASKING）并刷新拓扑
 * - Sentinel 通过 `SENTINEL get-master-addr-by-name` 查询主节点，失败后重连
 *
 * 会话负载使用长度前缀二进制格式，支持任意字符。
 */
class NEFORCE_API redis_session_store final : public session_store {
public:
    /**
     * @brief 使用既有单节点连接构造
     * @param conn 已建立的 Redis 连接
     */
#ifdef NEFORCE_SUPPORT_HIREDIS
    explicit redis_session_store(redis_connect& conn);
#endif

    /**
     * @brief 使用单个种子节点构造
     * @param seed 种子节点
     * @param options 拓扑选项
     * @param factory 传输工厂，空表示使用默认 hiredis 实现
     */
    explicit redis_session_store(redis_endpoint seed, redis_session_options options = {},
                                 redis_transport_factory factory = {});

    /**
     * @brief 使用多个种子节点构造
     * @param seeds 种子节点列表
     * @param options 拓扑选项
     * @param factory 传输工厂，空表示使用默认 hiredis 实现
     */
    redis_session_store(vector<redis_endpoint> seeds, redis_session_options options = {},
                        redis_transport_factory factory = {});

    ~redis_session_store() override;

    optional<http_session> load(const string& id) override;
    void save(const http_session& session) override;
    void remove(const string& id) override;
    string regenerate(const string& old_id, http_session& session) override;
    NEFORCE_NODISCARD bool exists(const string& id) const override;
    void cleanup() override;
    NEFORCE_NODISCARD size_t count() const override;

    /**
     * @brief 序列化会话
     * @param session 会话
     * @return 长度前缀二进制数据
     */
    NEFORCE_NODISCARD static string serialize_session(const http_session& session);

    /**
     * @brief 反序列化会话
     * @param id 会话 ID
     * @param payload 序列化数据
     * @return 成功返回会话，格式非法返回空
     */
    NEFORCE_NODISCARD static optional<http_session> deserialize_session(const string& id, string_view payload);

private:
    struct route_state {
        shared_ptr<redis_transport> transport;
        uint16_t slot{0};
    };

    redis_session_options options_;
    redis_transport_factory factory_;
    vector<redis_endpoint> seeds_;

    mutable mutex mutex_;
    mutable recursive_mutex command_mutex_;
    mutable size_t round_robin_{0};
    mutable flat_unordered_map<uint16_t, shared_ptr<redis_transport>> slot_cache_;
    mutable flat_unordered_map<string, shared_ptr<redis_transport>> endpoint_cache_;
    mutable vector<redis_endpoint> masters_;
    mutable shared_ptr<redis_transport> sentinel_transport_;
    mutable shared_ptr<redis_transport> master_transport_;
    shared_ptr<redis_transport> legacy_transport_;

    NEFORCE_NODISCARD shared_ptr<redis_transport> make_transport(const redis_endpoint& endpoint) const;
    NEFORCE_NODISCARD shared_ptr<redis_transport> transport_for(const redis_endpoint& endpoint) const;
    NEFORCE_NODISCARD shared_ptr<redis_transport> sentinel_connection() const;
    NEFORCE_NODISCARD shared_ptr<redis_transport> master_connection() const;
    NEFORCE_NODISCARD shared_ptr<redis_transport> route_for(string_view key, uint16_t& slot) const;
    NEFORCE_NODISCARD redis_reply execute_on(const redis_endpoint& endpoint, const vector<string>& args) const;
    NEFORCE_NODISCARD redis_reply execute_key(string_view key, const vector<string>& args) const;
    NEFORCE_NODISCARD redis_reply execute_any(const vector<string>& args) const;
    NEFORCE_NODISCARD bool refresh_cluster_topology() const;
    NEFORCE_NODISCARD vector<shared_ptr<redis_transport>> scan_targets() const;
    NEFORCE_NODISCARD vector<string> scan_keys(const shared_ptr<redis_transport>& transport, string_view match) const;
    NEFORCE_NODISCARD bool is_sentinel() const noexcept { return options_.mode == redis_topology_mode::sentinel; }
};

/** @} */ // HTTPSession

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_SESSION_STORE_REDIS_HPP__
