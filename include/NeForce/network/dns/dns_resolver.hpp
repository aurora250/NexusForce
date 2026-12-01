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
#include "NeForce/network/dns/dns_message.hpp"
#include "NeForce/network/tcp/tcp_socket.hpp"
#include "NeForce/network/udp_socket.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

/**
 * @addtogroup DNS DNS
 * @{
 */

class dnssec_validator;
struct dnssec_validation;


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
        bool doh_verify{true};               ///< 是否校验 DoH 证书
        bool doh_http2{true};                ///< DoH 是否优先协商 HTTP/2，失败回退 HTTP/1.1
        bool validate_dnssec{false};         ///< 是否本地验证 DNSSEC 链
        bool use_cookies{false};             ///< 是否自动协商 DNS Cookie
    };

private:
    struct dns_query_state;

    struct pending_entry {
        weak_ptr<dns_query_state> op;                             ///< 待处理查询操作
        byte_vector query_data;                                   ///< 查询数据
        steady_clock::time_point created_at{steady_clock::now()}; ///< 创建时间
    };

    struct cache_entry {
        dns_query_result result;             ///< 查询结果
        steady_clock::time_point created_at; ///< 创建时间
        seconds ttl{0};                      ///< 生效 TTL
    };

    struct cookie_state {
        byte_vector client_cookie;             ///< 8 字节客户端 Cookie
        byte_vector server_cookie;             ///< 8–32 字节服务端 Cookie
        steady_clock::time_point created{0_s}; ///< 客户端 Cookie 创建时间
    };

    struct cookie_store {
        flat_unordered_map<string, cookie_state> entries; ///< 上游键到 Cookie 状态
        mutex mutex;                                      ///< 保护 Cookie 状态
    };

    config config_{};                               ///< 客户端配置
    flat_unordered_map<string, cache_entry> cache_; ///< DNS 缓存
    mutable shared_mutex cache_mutex_;              ///< 缓存互斥锁
    seconds cache_ttl_{300};                        ///< 缓存 TTL 上限
    bool use_tcp_ = false;                          ///< 是否强制使用 TCP

    bool recursion_desired_ = true;                        ///< 是否期望递归查询
    uint16_t edns_udp_payload_{edns::default_udp_payload}; ///< EDNS0 UDP载荷大小
    bool dnssec_ok_ = false;                               ///< 是否请求DNSSEC
    bool require_dnssec_ = false;                          ///< 是否要求上游返回已认证数据
    vector<dns_edns_option> edns_options_;                 ///< 每个查询附加的 EDNS0 选项

    udp_socket shared_socket_;                         ///< 共享 UDP socket
    mutable mutex tcp_pool_mutex_;                     ///< 串行化同步 TCP 查询
    unique_ptr<tcp_socket> tcp_pool_;                  ///< 可复用的同步 TCP 连接
    steady_clock::time_point tcp_pool_last_used_{0_s}; ///< TCP 池最近使用时间
    unique_ptr<dnssec_validator> dnssec_validator_;    ///< 本地 DNSSEC 验证器
    mutable mutex dnssec_mutex_;                       ///< 串行化 DNSSEC 验证与验证器创建
    unique_ptr<thread_pool> dnssec_pool_;              ///< 异步查询的 DNSSEC 验证线程池
    mutable mutex dnssec_pool_mutex_;                  ///< 保护验证线程池创建

    shared_ptr<cookie_store> cookies_{make_shared<cookie_store>()}; ///< 可与子解析器共享的 Cookie 存储
    flat_unordered_map<uint16_t, pending_entry> pending_queries_;   ///< 待处理查询
    mutable mutex pending_mutex_;                                   ///< 待处理查询互斥锁
    mutable mutex send_mutex_;                                      ///< 发送互斥锁
    reactor* ctx_{nullptr};                                         ///< 异步 I/O 执行上下文
    atomic<bool> io_running_{false};                                ///< I/O循环运行标志

    uint8_t max_udp_retries_{edns::max_udp_retries};  ///< UDP最大重试次数
    bool case_randomize_{true};                       ///< 0x20 随机大小写编码开关
    uint32_t query_count_{0};                         ///< 距上次源端口轮换的查询计数
    steady_clock::time_point socket_created_at_{0_s}; ///< 当前共享socket的创建时间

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
    void close_tcp_pool() noexcept;
    vector<string> search_candidates(string_view domain) const;
    optional<dns_query_result> lookup_hosts(string_view domain, dns_record::raw type) const;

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
    task<result<dns_query_result>> async_transport(string domain, dns_record::raw type, dns_class qclass,
                                                   cancellation_slot slot);
#endif

public:
    /**
     * @brief 默认构造函数
     */
    dns_resolver() = default;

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
    void set_config(config cfg) noexcept {
        config_ = move(cfg);
        reset_dnssec_validator();
    }

    /**
     * @brief 设置超时时间
     * @param timeout 超时时间
     */
    void set_timeout(const milliseconds timeout) noexcept { config_.timeout = timeout; }

    /**
     * @brief 获取单轮查询超时时间
     * @return 当前单轮查询超时
     */
    NEFORCE_NODISCARD milliseconds timeout() const noexcept { return config_.timeout; }

    /**
     * @brief 设置是否使用 TCP
     * @param use_tcp 是否使用 TCP
     */
    void set_use_tcp(const bool use_tcp) noexcept { use_tcp_ = use_tcp; }

    /**
     * @brief 设置缓存 TTL 上限
     * @param ttl 缓存生存时间上限
     */
    void set_cache_ttl(const seconds ttl) noexcept { cache_ttl_ = ttl; }

    /**
     * @brief 设置是否期望递归查询
     * @param rd 是否期望递归
     */
    void set_recursion_desired(const bool rd) { recursion_desired_ = rd; }

    /**
     * @brief 启用或禁用递归迭代解析
     * @param enable true 时从根提示开始逐级跟随委派
     * @note 迭代解析要求能直接访问根服务器与各权威服务器，启用后忽略 `server`/`servers` 的递归上游配置
     */
    void set_iterative(const bool enable) noexcept { config_.iterative = enable; }

    /**
     * @brief 是否启用递归迭代解析
     * @return 启用返回 true
     */
    NEFORCE_NODISCARD bool iterative() const noexcept { return config_.iterative; }

    /**
     * @brief 设置 EDNS0 UDP 载荷大小
     * @param payload_size UDP 载荷大小
     */
    void set_edns_udp_payload(const uint16_t payload_size) noexcept {
        edns_udp_payload_ = payload_size < 512
                                    ? 512
                                    : (payload_size > edns::max_udp_payload ? edns::max_udp_payload : payload_size);
    }

    /**
     * @brief 设置每个查询附加的 EDNS0 选项
     * @param options 选项列表
     */
    void set_edns_options(vector<dns_edns_option> options) noexcept { edns_options_ = move(options); }

    /**
     * @brief 获取当前 EDNS0 选项
     * @return 选项列表
     */
    NEFORCE_NODISCARD const vector<dns_edns_option>& edns_options() const noexcept { return edns_options_; }

    /**
     * @brief 启用或禁用自动 DNS Cookie 协商
     * @param enable true 时为每个上游生成并持久化客户端 Cookie，保存服务端 Cookie
     * @note 若 `set_edns_options()` 中已包含 COOKIE 选项，则手动选项优先
     */
    void set_cookies(const bool enable) noexcept { config_.use_cookies = enable; }

    /**
     * @brief 是否启用自动 DNS Cookie 协商
     * @return 启用返回 true
     */
    NEFORCE_NODISCARD bool cookies() const noexcept { return config_.use_cookies; }

    /**
     * @brief 设置是否请求 DNSSEC
     * @param ok 是否启用 DNSSEC
     */
    void set_dnssec_ok(const bool ok) noexcept { dnssec_ok_ = ok; }

    /**
     * @brief 要求使用已通过 DNSSEC 验证的上游应答
     * @param require true 时拒绝 AD=0 的应答
     * @note 本库不执行本地 RRSIG/DS 链验证
     */
    void set_require_dnssec(const bool require) noexcept {
        require_dnssec_ = require;
        if (require) {
            dnssec_ok_ = true;
        }
    }

    /**
     * @brief 是否要求上游 DNSSEC 认证
     * @return 要求返回 true
     */
    NEFORCE_NODISCARD bool require_dnssec() const noexcept { return require_dnssec_; }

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
    NEFORCE_NODISCARD bool validate_dnssec() const noexcept { return config_.validate_dnssec; }

    /**
     * @brief 设置UDP最大重试次数
     * @param retries 重试次数上限
     */
    void set_max_udp_retries(const uint8_t retries) noexcept { max_udp_retries_ = retries; }

    /**
     * @brief 获取UDP最大重试次数
     * @return 当前重试次数上限
     */
    NEFORCE_NODISCARD uint8_t max_udp_retries() const noexcept { return max_udp_retries_; }

    /**
     * @brief 设置0x20随机大小写编码开关
     * @param enable 是否启用
     */
    void set_randomize_case(const bool enable) noexcept { case_randomize_ = enable; }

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
    // TODO: using ip_address instead of using ip string_view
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
