#ifndef NEFORCE_NETWORK_DNS_DNS_RESOLVER_HPP__
#define NEFORCE_NETWORK_DNS_DNS_RESOLVER_HPP__

/**
 * @file dns_resolver.hpp
 * @brief DNS客户端实现
 *
 * 此文件提供了DNS客户端的功能实现，支持DNS查询、记录解析和缓存管理。
 * 支持UDP和TCP协议，提供同步和异步查询接口。
 */

#include "NeForce/core/async/execution/thread_pool.hpp"
#include "NeForce/core/async/future/promise.hpp"
#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/file/path.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/weak_ptr.hpp"
#include "NeForce/core/sync/shared_mutex.hpp"
#include "NeForce/core/time/clocks.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/dns/dns_cache.hpp"
#include "NeForce/network/dns/dns_server_pool.hpp"
#include "NeForce/network/dns/dns_system_config.hpp"
#include "NeForce/network/ssl/ssl_socket.hpp"
#include "NeForce/network/udp_socket.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

class hpack_encoder;
class hpack_decoder;

NEFORCE_END_HTTP__
NEFORCE_BEGIN_DNS__

/**
 * @addtogroup DNS DNS
 * @{
 */

class dnssec_validator;
struct dnssec_validation;

/**
 * @struct dns_endpoint
 * @brief DNS 解析得到的地址与端口
 */
struct NEFORCE_API dns_endpoint {
    ip_address address;       ///< 地址
    ports port{ports::undef}; ///< 端口
};


/**
 * @class dns_resolver
 * @brief DNS 解析器
 *
 * 支持存根（stub）与迭代（iterative）两种模式。
 * 存根模式向配置的递归上游查询，迭代模式从根提示开始逐级跟随委派并使用 RD=0 直接查询权威服务器。
 *
 * 提供缓存、超时/重试、EDNS0、TCP fallback、同步/异步 DoT/DoH、
 * 搜索域/hosts、上游故障切换与可选的本地 DNSSEC 链验证。
 *
 * 主要功能：
 * - DNS查询
 * - DNS缓存
 * - 同步/异步查询
 * - 批量查询
 * - IPv4 / IPv6 反向查询
 * - TCP/UDP协议自动切换
 * - UDP超时自动重试
 * - 0x20 随机大小写编码与响应校验
 * - 源端口定期轮换
 * - 根提示迭代解析、委派/glue/bailiwick 校验
 * - DNSSEC RRSIG/DNSKEY/DS 链验证与 NSEC/NSEC3 否定证明
 */
class NEFORCE_API dns_resolver {
public:
    /**
     * @struct config
     * @brief DNS客户端配置
     */
    struct config {
        string server{"8.8.8.8"};            ///< 主 DNS 服务器地址
        vector<string> servers;              ///< 可选故障切换服务器列表
        vector<string> root_servers;         ///< 迭代解析根服务器地址，空时使用内置根提示
        uint8_t max_iterative_depth{32};     ///< 迭代委派最大深度
        ports port{ports::dns};              ///< DNS服务器端口
        ports dot_port{ports::dot};          ///< DoT 端口
        milliseconds timeout{5000};          ///< 单轮查询超时时间
        vector<string> search_domains;       ///< 搜索域，空表示不追加
        path hosts_file;                     ///< hosts 文件路径，空表示平台默认路径
        string tls_server_name;              ///< DoT SNI/证书校验名，空表示使用 server
        string doh_url;                      ///< DoH endpoint
        string doh_server;                   ///< DoH 连接地址，空时要求 doh_url 主机为 IP
        string doh_tls_name;                 ///< DoH TLS SNI，空时使用 doh_url 主机名
        vector<string> dnssec_trust_anchors; ///< DS 信任锚，空用根区锚
        uint8_t ndots{1};                    ///< 名称至少包含多少个点才优先按绝对名查询
        bool use_tls{false};                 ///< 是否使用 DNS over TLS
        bool verify_tls{true};               ///< 是否校验 DoT 证书
        bool use_hosts{true};                ///< 是否在发起网络查询前检查 hosts
        bool iterative{false};               ///< 是否从根提示开始执行迭代解析
        bool qname_minimization{false};      ///< 迭代解析是否启用 RFC 9156 QNAME 最小化
        bool doh_verify{true};               ///< 是否校验 DoH 证书
        bool doh_http2{true};                ///< DoH 是否优先协商 HTTP/2，失败回退 HTTP/1.1
        bool validate_dnssec{false};         ///< 是否本地验证 DNSSEC 链
        bool use_cookies{false};             ///< 是否自动协商 DNS Cookie
        bool tcp_fastopen{false};            ///< 是否尝试 TCP Fast Open（平台支持时）
        bool use_edns{true};                 ///< 是否在查询中携带 EDNS0 OPT
        bool edns_fallback{true};            ///< EDNS 不受支持时是否自动无 EDNS 重试
        bool use_system_config{false};       ///< 构造时是否加载系统 DNS 配置
        dns_cache_config cache;              ///< 缓存容量/TTL/陈旧/预取策略
        dns_server_pool::config health;      ///< 上游健康评分/隔离/动态超时策略
    };

private:
    struct dns_query_state;

    struct async_doh_h2_connection;

    struct pending_entry {
        weak_ptr<dns_query_state> op;                             ///< 待处理查询操作
        byte_vector query_data;                                   ///< 查询数据
        steady_clock::time_point created_at{steady_clock::now()}; ///< 创建时间
    };

    struct cookie_state {
        byte_vector client_cookie;                    ///< 8 字节客户端 Cookie
        byte_vector server_cookie;                    ///< 8–32 字节服务端 Cookie
        steady_clock::time_point created{seconds{0}}; ///< 客户端 Cookie 创建时间
    };

    struct cookie_store {
        flat_unordered_map<string, cookie_state> entries; ///< 上游键到 Cookie 状态
        mutex mtx;                                        ///< 保护 Cookie 状态
    };

    config config_;                             ///< 客户端配置
    unique_ptr<dns_cache> cache_;               ///< LRU/TTL/陈旧/预取缓存
    unique_ptr<dns_server_pool> server_pool_;   ///< 上游健康池
    optional<dns_system_config> system_config_; ///< 最近加载的系统 DNS 配置
    seconds cache_ttl_{300};                    ///< 缓存 TTL 上限
    bool use_tcp_ = false;                      ///< 是否强制使用 TCP

    bool recursion_desired_ = true;                        ///< 是否期望递归查询
    uint16_t edns_udp_payload_{edns::default_udp_payload}; ///< EDNS0 UDP载荷大小
    bool dnssec_ok_ = false;                               ///< 是否请求DNSSEC
    bool require_dnssec_ = false;                          ///< 是否要求上游返回已认证数据
    vector<dns_edns_option> edns_options_;                 ///< 每个查询附加的 EDNS0 选项

    udp_socket shared_socket_;                                ///< 共享 UDP socket
    mutable mutex tcp_pool_mutex_;                            ///< 串行化同步 TCP 查询
    unique_ptr<tcp_socket> tcp_pool_;                         ///< 可复用的同步 TCP 连接
    steady_clock::time_point tcp_pool_last_used_{seconds{0}}; ///< TCP 池最近使用时间
    unique_ptr<dnssec_validator> dnssec_validator_;           ///< 本地 DNSSEC 验证器
    mutable mutex dnssec_mutex_;                              ///< 串行化 DNSSEC 验证与验证器创建
    unique_ptr<thread_pool> dnssec_pool_;                     ///< 异步查询的 DNSSEC 验证线程池
    mutable mutex dnssec_pool_mutex_;                         ///< 保护验证线程池创建

    shared_ptr<cookie_store> cookies_{make_shared<cookie_store>()};                 ///< 可与子解析器共享的 Cookie 存储
    flat_unordered_map<string, shared_ptr<tls_session>> tls_sessions_;              ///< DoT TLS 会话缓存
    mutable mutex tls_session_mutex_;                                               ///< 保护 TLS 会话缓存
    mutable flat_unordered_map<string, steady_clock::time_point> edns_unsupported_; ///< 已知不支持 EDNS 的上游
    mutable mutex edns_state_mutex_;                                                ///< 保护 EDNS 能力状态
    unique_ptr<ssl_socket> doh_h2_socket_;                                          ///< 复用的 DoH HTTP/2 连接
    mutable mutex doh_h2_mutex_;                                                    ///< 保护 DoH HTTP/2 连接
    uint32_t doh_h2_next_stream_{1};                                                ///< 下一个 HTTP/2 流 ID
    unique_ptr<http::hpack_encoder> doh_h2_encoder_;                                ///< 复用的 HPACK 编码器
    unique_ptr<http::hpack_decoder> doh_h2_decoder_;                                ///< 复用的 HPACK 解码器
    vector<unique_ptr<async_doh_h2_connection>> async_doh_h2_idle_;                 ///< 异步 DoH 连接池
    mutable mutex async_doh_h2_mutex_;                                              ///< 保护异步 DoH 连接池
    vector<unique_ptr<ssl_socket>> async_tls_idle_;                                 ///< 异步 DoT 空闲连接池
    mutable mutex async_tls_pool_mutex_;                                            ///< 保护异步 DoT 空闲连接池
    flat_unordered_map<uint16_t, pending_entry> pending_queries_;                   ///< 待处理查询
    mutable mutex pending_mutex_;                                                   ///< 待处理查询互斥锁
    mutable mutex send_mutex_;                                                      ///< 发送互斥锁
    reactor* ctx_{nullptr};                                                         ///< 异步 I/O 执行上下文
    atomic<bool> io_running_{false};                                                ///< I/O循环运行标志

    uint8_t max_udp_retries_{edns::max_udp_retries};         ///< UDP最大重试次数
    bool case_randomize_{true};                              ///< 0x20 随机大小写编码开关
    uint32_t query_count_{0};                                ///< 距上次源端口轮换的查询计数
    steady_clock::time_point socket_created_at_{seconds{0}}; ///< 当前共享socket的创建时间

private:
    void ensure_io_started();
    void start_io();
    void stop_io();
    void register_shared_receive();
    void on_udp_readable(error_code ec);
    void process_udp_receive();
    void dispatch_to_op(uint16_t txid, byte_vector response);
    void unregister_query(uint16_t txid);

    void send_query(const byte_vector& query);
    void maybe_rotate_socket();
    void rotate_socket();

    optional<dns_query_result> check_cache(const string& key);
    optional<dns_query_result> check_stale_cache(const string& key);
    void update_cache(const string& key, const dns_query_result& result);

    dns_query_result query_single(string_view domain, dns_record::raw type, dns_class qclass);
    dns_query_result query_iterative_sync(string_view domain, dns_record::raw type, dns_class qclass);
    dns_query_result query_tcp_sync(string_view domain, dns_record::raw type, dns_class qclass);
    dns_query_result query_doh_sync(string_view domain, dns_record::raw type, dns_class qclass);
    dns_query_result fetch_dnssec_record(string_view name, dns_record::raw type);
    dnssec_validator& dnssec();
    void reset_dnssec_validator() noexcept;
    string cookie_key() const;
    string cookie_key_for(const ip_address& server) const;
    vector<dns_edns_option> effective_edns_options(const string& key);
    void update_cookie(const string& key, const dns_query_result& result);
    void reset_server_cookie(const string& key);
    NEFORCE_NODISCARD bool edns_available(const string& server_key) const;
    void mark_edns_unsupported(const string& server_key);
    void mark_edns_supported(const string& server_key);
    shared_ptr<tls_session> find_tls_session(const string& key);
    void store_tls_session(const string& key, ssl_socket& socket);
    void close_tcp_pool() noexcept;
    vector<string> search_candidates(string_view domain) const;
    optional<dns_query_result> lookup_hosts(string_view domain, dns_record::raw type) const;
    void rebuild_cache();
    void rebuild_server_pool();
    dns_query_result query_with_pool(const string& candidate, dns_record::raw type, dns_class qclass);
    string ecs_scope_from_result(const dns_query_result& result) const;
    void apply_system_config(const dns_system_config& system_config);
    thread_pool* background_pool();
    void schedule_prefetch(const string& candidate, dns_record::raw type, dns_class qclass);

    shared_ptr<dns_query_state> start_query(string_view domain, dns_record::raw type, dns_class qclass,
                                            cancellation_slot* slot,
                                            function<void(error_code, dns_query_result)> handler);

#ifdef NEFORCE_STANDARD_20
    task<result<dns_query_result>> async_tls_query(string domain, dns_record::raw type, dns_class qclass,
                                                   cancellation_slot slot);
    task<result<dns_query_result>> async_doh_query(string domain, dns_record::raw type, dns_class qclass,
                                                   cancellation_slot slot);
    task<result<dns_query_result>> async_doh_h2_query(string domain, dns_record::raw type, dns_class qclass,
                                                      cancellation_slot slot);
    task<result<byte_vector>> async_doh_h2_exchange(ssl_socket& socket, const string& authority, const string& path,
                                                    const byte_vector& query, uint32_t stream_id, bool send_preface,
                                                    http::hpack_encoder& encoder, http::hpack_decoder& decoder,
                                                    cancellation_slot slot);
    task<result<dns_query_result>> async_transport(string domain, dns_record::raw type, dns_class qclass,
                                                   cancellation_slot slot);
#endif

public:
    /**
     * @brief 默认构造函数
     */
    dns_resolver();

    /**
     * @brief 构造函数
     * @param cfg 客户端配置
     * @param ctx 异步 I/O 执行上下文
     * @param use_tcp 是否强制使用 TCP
     * @throws dns_exception 配置无效时抛出
     */
    explicit dns_resolver(config cfg, reactor& ctx, bool use_tcp = false);

    ~dns_resolver();

    dns_resolver(const dns_resolver&) = delete;
    dns_resolver& operator=(const dns_resolver&) = delete;
    dns_resolver(dns_resolver&&) = delete;
    dns_resolver& operator=(dns_resolver&&) = delete;

    /**
     * @brief 设置客户端配置
     * @param cfg 新配置
     */
    void set_config(config cfg);

    /**
     * @brief 设置超时时间
     * @param timeout 超时时间
     */
    void set_timeout(milliseconds timeout) noexcept;

    /**
     * @brief 获取单轮查询超时时间
     * @return 当前单轮查询超时
     */
    NEFORCE_NODISCARD milliseconds timeout() const noexcept;

    /**
     * @brief 设置是否使用 TCP
     * @param use_tcp 是否使用 TCP
     */
    void set_use_tcp(bool use_tcp) noexcept;

    /**
     * @brief 设置缓存 TTL 上限
     * @param ttl 缓存生存时间上限
     */
    void set_cache_ttl(seconds ttl) noexcept;

    /**
     * @brief 设置是否期望递归查询
     * @param rd 是否期望递归
     */
    void set_recursion_desired(bool rd);

    /**
     * @brief 启用或禁用递归迭代解析
     * @param enable true 时从根提示开始逐级跟随委派
     * @note 迭代解析要求能直接访问根服务器与各权威服务器，启用后忽略 `server`/`servers` 的递归上游配置
     */
    void set_iterative(bool enable) noexcept;

    /**
     * @brief 是否启用递归迭代解析
     * @return 启用返回 true
     */
    NEFORCE_NODISCARD bool iterative() const noexcept;

    /**
     * @brief 设置 EDNS0 UDP 载荷大小
     * @param payload_size UDP 载荷大小
     */
    void set_edns_udp_payload(uint16_t payload_size) noexcept;

    /**
     * @brief 设置每个查询附加的 EDNS0 选项
     * @param options 选项列表
     */
    void set_edns_options(vector<dns_edns_option> options) noexcept;

    /**
     * @brief 获取当前 EDNS0 选项
     * @return 选项列表
     */
    NEFORCE_NODISCARD const vector<dns_edns_option>& edns_options() const noexcept;

    /**
     * @brief 启用或禁用自动 DNS Cookie 协商
     * @param enable true 时为每个上游生成并持久化客户端 Cookie，保存服务端 Cookie
     * @note 若 `set_edns_options()` 中已包含 COOKIE 选项，则手动选项优先
     */
    void set_cookies(bool enable) noexcept;

    /**
     * @brief 是否启用自动 DNS Cookie 协商
     * @return 启用返回 true
     */
    NEFORCE_NODISCARD bool cookies() const noexcept;

    /**
     * @brief 设置是否请求 DNSSEC
     * @param ok 是否启用 DNSSEC
     */
    void set_dnssec_ok(bool ok) noexcept;

    /**
     * @brief 要求使用已通过 DNSSEC 验证的上游应答
     * @param require true 时拒绝 AD=0 的应答
     * @note 本库不执行本地 RRSIG/DS 链验证
     */
    void set_require_dnssec(bool require) noexcept;

    /**
     * @brief 是否要求上游 DNSSEC 认证
     * @return 要求返回 true
     */
    NEFORCE_NODISCARD bool require_dnssec() const noexcept;

    /**
     * @brief 启用本地 DNSSEC 链验证
     * @param enable true 时对同步查询结果执行本地签名与 DS 链验证
     * @warning 不要与 `set_require_dnssec(true)` 同时启用，会拒绝本地链验证所需的原始 DNSKEY/DS 应答
     */
    void set_validate_dnssec(bool enable);

    /**
     * @brief 是否启用本地 DNSSEC 链验证
     * @return 启用返回 true
     */
    NEFORCE_NODISCARD bool validate_dnssec() const noexcept;

    /**
     * @brief 设置 UDP 最大重试次数
     * @param retries 重试次数上限
     */
    void set_max_udp_retries(uint8_t retries) noexcept;

    /**
     * @brief 获取 UDP 最大重试次数
     * @return 当前重试次数上限
     */
    NEFORCE_NODISCARD uint8_t max_udp_retries() const noexcept;

    /**
     * @brief 设置 0x20 随机大小写编码开关
     * @param enable 是否启用
     */
    void set_randomize_case(bool enable) noexcept;

    /**
     * @brief 计算缓存生效TTL
     * @param result 查询结果
     * @param cap TTL上限
     * @return 生效TTL
     * @note 失败结果固定使用否定缓存 TTL
     */
    static seconds effective_cache_ttl(const dns_query_result& result, seconds cap);

    /**
     * @brief 清空缓存
     */
    void clear_cache() noexcept;

    /**
     * @brief 设置缓存容量
     * @param capacity 最大条目数
     * @note 容量变化会重建缓存并清空现有条目
     */
    void set_cache_capacity(byte_size capacity);

    /**
     * @brief 设置陈旧缓存窗口
     * @param window 过期后仍可返回的时长，0 表示禁用
     */
    void set_serve_stale(seconds window);

    /**
     * @brief 设置预取阈值
     * @param threshold 剩余 TTL 低于该值时标记预取，0 表示禁用
     */
    void set_prefetch_threshold(seconds threshold);

    /**
     * @brief 获取缓存统计
     * @return 统计计数快照
     */
    NEFORCE_NODISCARD dns_cache_stats cache_stats() const;

    /**
     * @brief 设置异步 I/O 上下文
     * @param ctx reactor 引用
     */
    void set_context(reactor& ctx) noexcept;

    /**
     * @brief 获取异步 I/O 上下文
     * @return 上下文指针，未设置时为空
     */
    NEFORCE_NODISCARD reactor* context() const noexcept;

    /**
     * @brief 驱动一次异步 I/O 事件循环
     * @param timeout 最长等待时间，0 表示只轮询不等待
     */
    void poll(milliseconds timeout = milliseconds(0));

    /**
     * @brief 向异步 I/O 上下文投递任务
     * @param handler 任务
     */
    void post(function<void()> handler);

    /**
     * @brief 返回当前需要预取的缓存键
     * @return 缓存键列表
     */
    NEFORCE_NODISCARD vector<string> prefetch_keys() const;

    /**
     * @brief 主动刷新指定名称的缓存
     * @param domain 域名
     * @param type 记录类型
     * @param qclass 查询类
     */
    void prefetch(string_view domain, dns_record::raw type, dns_class qclass = dns_class::internet);

    /**
     * @brief 从系统配置加载名称服务器、搜索域、ndots、超时与 rotate
     * @return 成功加载返回 true
     */
    bool load_system_config();

    /**
     * @brief 应用显式系统配置
     * @param system_config 系统配置
     */
    void set_system_config(dns_system_config system_config);

    /**
     * @brief 系统配置变化时重新加载
     * @return 变化并应用返回 true
     */
    bool reload_system_config();

    /**
     * @brief 获取上游健康状态快照
     * @return 服务器状态列表
     */
    NEFORCE_NODISCARD vector<dns_server> server_health() const;

    /**
     * @brief 重置上游健康状态
     */
    void reset_server_health();

    /**
     * @brief 解析主机的 A/AAAA 地址
     * @param host 主机名
     * @param port 端口，默认 0
     * @param prefer_ipv6 是否优先 IPv6
     * @return Happy Eyeballs 顺序的地址列表
     */
    NEFORCE_NODISCARD vector<ip_address> resolve_host(string_view host, ports port = ports::undef,
                                                      bool prefer_ipv6 = false);

    /**
     * @brief 解析主机与服务的端点列表
     * @param host 主机名
     * @param service 服务名或数字端口
     * @param prefer_ipv6 是否优先 IPv6
     * @return 端点列表
     */
    NEFORCE_NODISCARD vector<dns_endpoint> resolve_endpoints(string_view host, string_view service,
                                                             bool prefer_ipv6 = false);

    /**
     * @brief 按 Happy Eyeballs 竞速连接多个端点
     * @param endpoints 候选端点，按优先级排列
     * @param timeout 总连接超时
     * @param attempt_delay 相邻候选启动间隔，默认 250ms
     * @return 首个连接成功的 socket，全部失败返回空
     */
    NEFORCE_NODISCARD static unique_ptr<tcp_socket> connect_endpoints(const vector<ip_address>& endpoints,
                                                                      milliseconds timeout,
                                                                      milliseconds attempt_delay = milliseconds(250));

    /**
     * @brief 解析主机并执行 Happy Eyeballs 竞速连接
     * @param host 主机名
     * @param service 服务名或数字端口
     * @param timeout 总连接超时
     * @param prefer_ipv6 是否优先 IPv6
     * @return 首个连接成功的 socket，全部失败返回空
     */
    NEFORCE_NODISCARD unique_ptr<tcp_socket> connect_host(string_view host, string_view service,
                                                          milliseconds timeout = milliseconds(5000),
                                                          bool prefer_ipv6 = false);

    /**
     * @brief 执行DNS查询
     * @param domain 域名
     * @param type 记录类型
     * @param qclass 查询类
     * @return 查询结果
     * @throws dns_exception 查询失败时抛出
     */
    dns_query_result query(string_view domain, dns_record::raw type = dns_record::A,
                           dns_class qclass = dns_class::internet);

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步DNS查询
     * @param domain 域名
     * @param type 记录类型
     * @param qclass 查询类
     * @param slot 取消槽
     * @return 查询结果或错误码
     */
    task<result<dns_query_result>> async_query(string domain, dns_record::raw type = dns_record::A,
                                               dns_class qclass = dns_class::internet, cancellation_slot slot = {});
#endif

    /**
     * @brief 解析 A 记录
     * @param domain 域名
     * @return IPv4 地址列表
     */
    vector<string> resolve_a(string_view domain);

    /**
     * @brief 解析 AAAA 记录
     * @param domain 域名
     * @return IPv6 地址列表
     */
    vector<string> resolve_aaaa(string_view domain);

    /**
     * @brief 解析 CNAME 记录
     * @param domain 域名
     * @return CNAME 别名列表
     */
    vector<string> resolve_cname(string_view domain);

    /**
     * @brief 解析 MX 记录
     * @param domain 域名
     * @return MX 记录列表，格式"优先级 域名"
     */
    vector<string> resolve_mx(string_view domain);

    /**
     * @brief 解析 TXT 记录
     * @param domain 域名
     * @return TXT 记录列表
     */
    vector<string> resolve_txt(string_view domain);

    /**
     * @brief 解析 SRV 记录
     * @param domain 域名
     * @return SRV 记录列表
     */
    vector<dns_srv_record> resolve_srv(string_view domain);

    /**
     * @brief 按 RFC 2782 优先级与权重排序 SRV 记录
     * @param domain 域名
     * @return 排序后的记录，最低 priority 组在前，组内按权重随机排列
     */
    vector<dns_srv_record> resolve_srv_ordered(string_view domain);

    /**
     * @brief 对已获得的 SRV 记录按 RFC 2782 排序
     * @param records 输入记录
     * @return 最低 priority 组在前，组内按权重随机排列
     */
    NEFORCE_NODISCARD static vector<dns_srv_record> order_srv_records(vector<dns_srv_record> records);

    /**
     * @brief 选择一条 SRV 目标
     * @param domain 域名
     * @return 首选记录；无记录时为空
     */
    NEFORCE_NODISCARD optional<dns_srv_record> select_srv(string_view domain);

    /**
     * @brief 解析 SOA 记录
     * @param domain 域名
     * @return SOA 记录
     */
    optional<dns_soa_record> resolve_soa(string_view domain);

    /**
     * @brief 构造反向查询域名
     * @param ip IPv4 或 IPv6 地址
     * @return 域名
     * @throws dns_exception 地址格式无效时抛出
     */
    static string reverse_name(string_view ip);

    /**
     * @brief 反向查询
     * @param ip IPv4 或 IPv6 地址
     * @return 域名，失败返回空字符串
     * @throws dns_exception IP 地址无效时抛出
     */
    string reverse_query(string_view ip);

    /**
     * @brief 批量查询
     * @param domains 域名列表
     * @param type 记录类型
     * @return 查询结果列表
     */
    vector<dns_query_result> batch_query(const vector<string>& domains, dns_record::raw type = dns_record::A);

    /**
     * @brief 构建 DNS 查询消息
     * @param domain 域名
     * @param type 记录类型
     * @param qclass 查询类
     * @param rd 是否期望递归
     * @param edns_enable 是否启用 EDNS0
     * @param dnssec_ok 是否请求 DNSSEC
     * @param edns_payload EDNS0 UDP 载荷大小
     * @param case_pattern 0x20 大小写模式
     * @param edns_options EDNS0 选项列表
     * @return 编码后的 DNS 查询消息
     */
    static byte_vector build_query(string_view domain, dns_record::raw type = dns_record::A,
                                   dns_class qclass = dns_class::internet, bool rd = true, bool edns_enable = true,
                                   bool dnssec_ok = false, uint16_t edns_payload = edns::default_udp_payload,
                                   string_view case_pattern = {}, const vector<dns_edns_option>& edns_options = {});

    /**
     * @brief 解析 DNS 响应消息
     * @param response 原始响应数据
     * @param expected_id 期望的查询 ID，0表示不校验
     * @param expected_question 期望的 QNAME
     * @return 解析后的查询结果
     * @throws dns_exception 解析或校验失败时抛出
     */
    static dns_query_result parse_response(const byte_vector& response, uint16_t expected_id = 0,
                                           string_view expected_question = {});
};

/** @} */ // DNS

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_DNS_DNS_RESOLVER_HPP__
