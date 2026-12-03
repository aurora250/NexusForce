#ifndef NEFORCE_NETWORK_SMTP_SMTP_TRANSPORT_POLICY_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_TRANSPORT_POLICY_HPP__

/**
 * @file smtp_transport_policy.hpp
 * @brief SMTP 传输安全策略
 *
 * 在 SMTP 投递链路上提供基于域名发布策略的传输层安全提升，
 * 收件域通过 DNS 与 HTTPS 发布 MTA-STS 策略，或通过 DNS 发布 DANE TLSA 记录，
 * 发送方在建立 TLS 后用本模块校验目标 MX 主机是否满足策略要求。
 *
 * @section smtp_transport_policy_standards 对齐的国际标准
 * - **RFC 8461**：SMTP MTA Strict Transport Security (MTA-STS)
 *   https://www.rfc-editor.org/rfc/rfc8461.html
 * - **RFC 8460**：SMTP TLS Reporting (TLS-RPT)
 *   https://www.rfc-editor.org/rfc/rfc8460.html
 * - **RFC 7672**：SMTP Security via Opportunistic DNS-Based Authentication of Named Entities (DANE)
 *   https://www.rfc-editor.org/rfc/rfc7672.html
 * - **RFC 6698**：The DNS-Based Authentication of Named Entities (DANE) TLSA Protocol
 *   https://www.rfc-editor.org/rfc/rfc6698.html
 * - **RFC 7671**：DANE Updates and Guidelines
 *   https://www.rfc-editor.org/rfc/rfc7671.html
 */

#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/container/map.hpp"
#include "NeForce/network/dns/dns_resolver.hpp"
#include "NeForce/network/ssl/x509_certificate.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

/**
 * @enum mta_sts_mode
 * @brief MTA-STS 策略模式
 */
enum class mta_sts_mode : uint8_t {
    none,    ///< 不要求 TLS
    testing, ///< 报告不合规投递但不阻断
    enforce  ///< 强制要求合规 TLS
};

/**
 * @struct mta_sts_policy
 * @brief MTA-STS 策略
 */
struct NEFORCE_API mta_sts_policy {
    mta_sts_mode mode{mta_sts_mode::none}; ///< 策略模式
    vector<string> mx;                     ///< 允许的 MX 主机模式，可含 *. 通配前缀
    seconds max_age{0};                    ///< 策略有效期的最大秒数
    system_clock::time_point fetched{};    ///< 策略的抓取时刻
    string policy_id;                      ///< _mta-sts TXT 记录 id
    string raw;                            ///< 策略原文
};

/**
 * @struct mta_sts_txt_record
 * @brief _mta-sts.<domain> TXT 记录中的版本与策略标识
 */
struct NEFORCE_API mta_sts_txt_record {
    string version; ///< 版本字段，合法值固定为 STSv1
    string id;      ///< 策略标识，由收件域在策略更新时变更
};

/**
 * @struct mta_sts_http_response
 * @brief 注入式 HTTP 结果
 */
struct NEFORCE_API mta_sts_http_response {
    int status_code{0}; ///< HTTP 状态码，传输失败时为 0
    string body;        ///< 响应正文
    string location;    ///< Location 响应头，仅在 3xx 时有意义
    string error;       ///< 传输错误描述，空表示请求已得到 HTTP 响应

    /**
     * @brief 判断是否得到了可用的 HTTP 响应
     * @return 无传输错误且状态码非 0 时返回 true
     */
    NEFORCE_NODISCARD bool has_response() const noexcept { return error.empty() && status_code != 0; }
};

/**
 * @enum mta_sts_status
 * @brief MTA-STS 策略结果状态
 */
enum class mta_sts_status : uint8_t {
    ok,                ///< 成功取得并解析策略
    no_record,         ///< `_mta-sts` TXT 记录不存在
    invalid_record,    ///< TXT 记录存在但版本或 id 非法
    dns_error,         ///< DNS 查询失败
    fetch_error,       ///< HTTPS 请求失败或返回非 2xx
    insecure_redirect, ///< 重定向目标不是 HTTPS
    too_large,         ///< 策略正文超过大小上限
    timeout,           ///< HTTPS 请求超时
    invalid_policy,    ///< 策略正文缺少必需字段或字段非法
    too_many_redirects ///< 重定向次数超过上限
};

/**
 * @struct mta_sts_result
 * @brief MTA-STS 策略结果
 */
struct NEFORCE_API mta_sts_result {
    mta_sts_status status{mta_sts_status::no_record}; ///< 结果状态
    mta_sts_policy policy;                            ///< 成功时的策略内容
    string reason;                                    ///< 人类可读的失败原因
    bool from_cache{false};                           ///< 是否直接命中内存缓存

    /**
     * @brief 判断抓取是否成功
     * @return 状态为 ok 时返回 true
     */
    NEFORCE_NODISCARD bool is_ok() const noexcept { return status == mta_sts_status::ok; }
};


/**
 * @class mta_sts_resolver
 * @brief MTA-STS 策略解析器与内存缓存
 *
 * 工作流程（RFC 8461 §3.3）：
 * 1. 查询 `_mta-sts.<domain>` TXT 记录，解析 `v=STSv1; id=...`；
 * 2. 若缓存中的同域策略 id 一致且未过期，直接返回缓存；
 * 3. 否则通过 `https://mta-sts.<domain>/.well-known/mta-sts.txt` 获取策略；
 * 4. 解析 `mode`、`mx`、`max_age` 并按 `max_age` 缓存。
 *
 * @note 所有网络与解析失败都通过 `mta_sts_result::status` 返回，不会向调用方抛出异常；
 *       但构造参数中的空 DNS 解析器指针会在调用时被判定为 dns_error。
 * @warning `fetch` 在默认 HTTP 通道上是阻塞调用；在事件循环线程内批量抓取时应放入线程池
 */
class NEFORCE_API mta_sts_resolver {
public:
    /**
     * @brief MTA-STS TXT 记录查询回调
     * @param name 完整查询域名
     * @return 该名称下所有 TXT 记录文本，空列表表示记录不存在
     */
    using txt_provider = function<vector<string>(string_view name)>;

    /**
     * @brief MTA-STS 策略 HTTP 抓取回调
     * @param url 完整 HTTPS URL
     * @return 一次请求的结果
     */
    using http_provider = function<mta_sts_http_response(string_view url)>;

public:
    /**
     * @brief 构造解析器
     * @param resolver DNS 解析器
     * @param ctx 异步 I/O 上下文
     */
    explicit mta_sts_resolver(dns::dns_resolver& resolver, reactor* ctx = nullptr);

    /**
     * @brief 构造使用自定义 provider 的解析器
     * @param resolver DNS 解析器
     * @param txt_provider TXT 记录查询回调，为空时使用 DNS 解析器
     * @param http_provider 策略抓取回调，为空时使用内置 HTTPS 客户端
     */
    mta_sts_resolver(dns::dns_resolver& resolver, txt_provider txt_provider, http_provider http_provider = {});

    ~mta_sts_resolver();

    mta_sts_resolver(const mta_sts_resolver&) = delete;
    mta_sts_resolver& operator=(const mta_sts_resolver&) = delete;
    mta_sts_resolver(mta_sts_resolver&&) = delete;
    mta_sts_resolver& operator=(mta_sts_resolver&&) = delete;

    /**
     * @brief 获取指定收件域的 MTA-STS 策略
     * @param domain 收件域
     * @return 抓取结果
     * @note 命中同 id 且未过期的缓存时 from_cache 为 true
     */
    NEFORCE_NODISCARD mta_sts_result fetch(string_view domain);

    /**
     * @brief 查询未过期的缓存策略
     * @param domain 收件域
     * @return 命中且未过期时返回策略副本，否则返回空
     */
    NEFORCE_NODISCARD optional<mta_sts_policy> cached(string_view domain) const;

    /**
     * @brief 删除指定域的缓存
     * @param domain 收件域
     * @return 成功则 true
     */
    bool invalidate(string_view domain);

    /**
     * @brief 清空全部缓存
     */
    void clear_cache();

    /**
     * @brief 设置 HTTPS 请求超时
     * @param timeout 连接、发送、接收各自的超时时间
     */
    void set_timeout(milliseconds timeout);

    /**
     * @brief 获取 HTTPS 请求超时
     * @return 当前超时时间
     */
    NEFORCE_NODISCARD milliseconds timeout() const noexcept;

    /**
     * @brief 设置策略正文大小上限
     * @param bytes 上限字节数
     */
    void set_max_policy_size(size_t bytes);

    /**
     * @brief 设置重定向次数上限
     * @param count 上限，默认 0 不跟随任何重定向
     * @note 设为非 0 时允许跟随重定向，但每一跳都必须是 HTTPS
     */
    void set_max_redirects(uint32_t count);

    /**
     * @brief 解析 MX 策略文本
     * @param text TXT 记录文本，形如 `v=STSv1; id=20240101T000000`
     * @return 合法时返回策略记录，否则返回空
     * @note 记录必须以 `v=STSv1` 开头，id 允许 1 至 32 位字母或数字
     */
    NEFORCE_NODISCARD static optional<mta_sts_txt_record> parse_txt(string_view text);

    /**
     * @brief 解析策略正文
     * @param text `响应正文
     * @return 解析成功时 `policy.raw` 为原文，`policy.fetched` 为当前时刻
     */
    NEFORCE_NODISCARD static mta_sts_result parse_policy(string_view text);

private:
    mta_sts_result resolve_txt(const string& host, mta_sts_txt_record& out);
    mta_sts_result fetch_policy_text(const string& host, const mta_sts_txt_record& txt);
    mta_sts_http_response http_get(string_view url);
    reactor* http_context();
    void store_cache(const string& host, const mta_sts_policy& policy);
    NEFORCE_NODISCARD bool cache_valid(const mta_sts_policy& policy) const noexcept;

    dns::dns_resolver* resolver_{nullptr};      ///< DNS 解析器
    reactor* ctx_{nullptr};                     ///< 外部异步 I/O 上下文
    unique_ptr<reactor> owned_ctx_;             ///< 未提供上下文时惰性创建的执行上下文
    txt_provider txt_provider_;                 ///< TXT 记录查询回调
    http_provider http_provider_;               ///< 策略抓取回调
    mutable mutex mutex_;                       ///< 保护缓存与惰性上下文
    mutable map<string, mta_sts_policy> cache_; ///< 按域名缓存的策略
    milliseconds timeout_{5000};                ///< HTTPS 超时
    size_t max_policy_size_{65536};             ///< 策略正文大小上限
    uint32_t max_redirects_{0};                 ///< 重定向次数上限，默认遵循 RFC 8461 不跟随重定向
};

/**
 * @brief 判断 MX 主机是否被 MTA-STS 策略允许
 * @param policy 已解析的策略
 * @param mx_host 待检查的 MX 主机名
 * @return 精确匹配或通配匹配成功时返回 true
 * @note 通配模式 `*.example.com` 只匹配一个最左标签
 */
NEFORCE_NODISCARD NEFORCE_API bool permits(const mta_sts_policy& policy, string_view mx_host);


/**
 * @enum dane_status
 * @brief DANE TLSA 校验结果状态
 */
enum class dane_status : uint8_t {
    none,     ///< 没有 TLSA 记录
    insecure, ///< 有 TLSA 记录，但没有可用于 SMTP 的 DANE-EE(usage 3) 记录
    valid,    ///< 至少一条 TLSA 记录与证书匹配
    invalid,  ///< TLSA 记录存在但均不匹配，或记录格式非法
    temperror ///< 临时性 DNS 故障
};

/**
 * @struct dane_tlsa_record
 * @brief TLSA 记录
 */
struct NEFORCE_API dane_tlsa_record {
    uint8_t usage{0};    ///< 证书用途：0=PKIX-TA，1=PKIX-EE，2=DANE-TA，3=DANE-EE
    uint8_t selector{0}; ///< 选择器：0=完整证书，1=SubjectPublicKeyInfo
    uint8_t matching{0}; ///< 匹配方式：0=精确匹配，1=SHA-256，2=SHA-512
    byte_vector data;    ///< 关联数据
};

/**
 * @struct dane_policy
 * @brief DANE 校验结果
 */
struct NEFORCE_API dane_policy {
    dane_status status{dane_status::none}; ///< 校验状态
    vector<dane_tlsa_record> records;      ///< 全部 TLSA 记录
    string reason;                         ///< 说明
};


/**
 * @class dane_checker
 * @brief DANE TLSA 证书检查器
 *
 * 校验流程：
 * 1. 查询 `_<port>._tcp.<host>` 的 TLSA 记录
 * 2. 只采用 usage 3（DANE-EE）记录校验服务器证书
 * 3. 按 selector 选择完整证书或 SubjectPublicKeyInfo 再比较
 *
 * @note TLSA 记录不存在时返回 none，存在但无 usage 3 时返回 insecure，证书不匹配或记录格式非法时返回 invalid
 */
class NEFORCE_API dane_checker {
public:
    /**
     * @brief DANE TLSA 原始 RDATA 查询回调
     * @param name 完整查询域名，形如 `_25._tcp.mail.example.com`
     * @return 所有 TLSA 记录的原始 RDATA
     */
    using tlsa_provider = function<vector<byte_vector>(string_view name)>;

public:
    /**
     * @brief 构造使用 DNS 解析器的检查器
     * @param resolver DNS 解析器
     */
    explicit dane_checker(dns::dns_resolver& resolver);

    /**
     * @brief 构造使用自定义 TLSA provider 的检查器
     * @param resolver DNS 解析器
     * @param provider TLSA RDATA 查询回调；为空时使用 DNS 解析器
     */
    dane_checker(dns::dns_resolver& resolver, tlsa_provider provider);

    /**
     * @brief 使用证书 DER 校验目标主机的 TLSA 记录
     * @param host 目标 MX 主机名
     * @param port 目标端口
     * @param certificate_der 服务器证书的 DER 编码
     * @return 校验结果
     */
    NEFORCE_NODISCARD dane_policy check(string_view host, uint16_t port, const byte_vector& certificate_der) const;

    /**
     * @brief 使用 x509_certificate 校验目标主机的 TLSA 记录
     * @param host 目标 MX 主机名
     * @param port 目标端口
     * @param certificate 服务器证书
     * @return 校验结果
     */
    NEFORCE_NODISCARD dane_policy check_certificate(string_view host, uint16_t port,
                                                    const x509_certificate& certificate) const;

    /**
     * @brief 从 TLSA RDATA 解析记录
     * @param rdata 原始 RDATA
     * @return 字段合法时返回记录，长度不足或字段越界时返回空
     */
    NEFORCE_NODISCARD static optional<dane_tlsa_record> parse_tlsa(const byte_vector& rdata);

    /**
     * @brief 构造 TLSA 查询域名
     * @param host 目标主机名
     * @param port 目标端口
     * @return `_<port>._tcp.<host>`
     */
    NEFORCE_NODISCARD static string query_name(string_view host, uint16_t port);

private:
    dns::dns_resolver* resolver_{nullptr}; ///< DNS 解析器
    tlsa_provider provider_;               ///< TLSA RDATA 查询回调
};

/** @} */ // SMTP

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_TRANSPORT_POLICY_HPP__
