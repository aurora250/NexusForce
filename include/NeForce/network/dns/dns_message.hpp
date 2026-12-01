#ifndef NEFORCE_NETWORK_DNS_DNS_MESSAGE_HPP__
#define NEFORCE_NETWORK_DNS_DNS_MESSAGE_HPP__

/**
 * @file dns_message.hpp
 * @brief DNS协议消息定义
 *
 * 此文件定义了DNS协议的消息结构和相关枚举类型，用于DNS查询和响应。
 * 包括DNS操作码、查询类型、响应码、记录类型等核心定义。
 *
 * 主要功能：
 * - DNS操作码定义（标准查询、反向查询、状态查询等）
 * - DNS查询类型定义（Internet、CHAOS、HESIOD等）
 * - DNS响应码定义（无错误、格式错误、服务器失败等）
 * - DNS记录结构（A、NS、CNAME、MX、TXT、AAAA、SRV等）
 * - DNS查询结果结构（答案、权威、附加记录）
 * - DNS异常类定义
 */

#include "NeForce/core/string/string.hpp"
#include "NeForce/core/time/duration.hpp"
#include "NeForce/network/util/network_exception.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @class dns_exception
 * @brief DNS异常类
 */
class dns_exception final : public network_exception {
public:
    explicit dns_exception(const string& info) :
    network_exception(info) {}

    dns_exception(const string& info, const network_errc code) :
    network_exception(info, error_code{static_cast<int>(code), network_category()}) {}

    /**
     * @brief 创建超时异常
     * @return DNS异常对象
     */
    static dns_exception timeout() { return {"DNS query timeout", network_errc::timeout}; }

    /**
     * @brief 创建网络错误异常
     * @param detail 错误详情
     * @param code 错误码
     * @return DNS异常对象
     */
    static dns_exception network_error(const string& detail, const network_errc code = network_errc::network_error) {
        return {"Network error: " + detail, code};
    }

    /**
     * @brief 创建解析错误异常
     * @param detail 错误详情
     * @return DNS异常对象
     */
    static dns_exception parse_error(const string& detail) {
        return {"Parse error: " + detail, network_errc::parse_error};
    }

    NEFORCE_NODISCARD const char* type() const noexcept override { return "dns_exception"; }
};

/** @} */ // Exceptions

/**
 * @defgroup DNS DNS
 * @brief DNS组件
 *
 * 本模块提供 DNS 消息构建/解析、存根与迭代解析、缓存、常用记录类型、
 * EDNS0、同步/异步 DoT/DoH（含 HTTP/2）、DNSSEC 本地验证与否定证明，
 * 以及 AXFR/IXFR 区域传输。
 *
 * @section standards 对齐的国际标准
 *
 * **DNS 核心协议规范：**
 * - **IETF STD 13 / RFC 1034**：域名 — 概念与设施
 *   https://www.rfc-editor.org/rfc/rfc1034.html
 * - **IETF STD 13 / RFC 1035**：域名 — 实现与规范
 *   https://www.rfc-editor.org/rfc/rfc1035.html
 *
 * **DNS 扩展与更新：**
 * - **IETF RFC 2181**：DNS 规范的澄清
 *   https://www.rfc-editor.org/rfc/rfc2181.html
 * - **IETF RFC 6891**：DNS 扩展机制 (EDNS0)
 *   https://www.rfc-editor.org/rfc/rfc6891.html
 * - **IETF RFC 7871**：EDNS Client Subnet
 *   https://www.rfc-editor.org/rfc/rfc7871.html
 * - **IETF RFC 7873**：DNS Cookies
 *   https://www.rfc-editor.org/rfc/rfc7873.html
 * - **IETF RFC 7830**：EDNS Padding
 *   https://www.rfc-editor.org/rfc/rfc7830.html
 *
 * **DNS 记录类型定义：**
 * - **IANA DNS Parameters Registry**：DNS 参数注册表
 *   https://www.iana.org/assignments/dns-parameters/dns-parameters.xhtml
 *
 * **DNS 传输协议：**
 * - **IETF RFC 7766**：DNS over TCP 实现要求
 *   https://www.rfc-editor.org/rfc/rfc7766.html
 * - **IETF RFC 7858**：DNS over TLS
 *   https://www.rfc-editor.org/rfc/rfc7858.html
 * - **IETF RFC 8484**：DNS over HTTPS (DoH)
 *   https://www.rfc-editor.org/rfc/rfc8484.html
 *
 * **DNSSEC：**
 * - **IETF RFC 4033 / 4034 / 4035**：DNSSEC 简介、资源记录与协议修改
 * - **IETF RFC 5155**：NSEC3 哈希认证拒绝
 * - **IETF RFC 5702 / 6605 / 8080**：RSA、ECDSA、Ed25519 签名算法
 *
 * **IPv6 地址记录：**
 * - **IETF RFC 3596**：DNS 对 IPv6 的扩展 (AAAA 记录)
 *   https://www.rfc-editor.org/rfc/rfc3596.html
 *
 * **邮件交换记录：**
 * - **IETF RFC 1035 §3.3.9**：MX 记录定义
 * - **IETF RFC 7505**：空 MX 记录（"." 表示不接收邮件）
 *   https://www.rfc-editor.org/rfc/rfc7505.html
 *
 * **服务定位记录：**
 * - **IETF RFC 2782**：DNS SRV 记录
 *   https://www.rfc-editor.org/rfc/rfc2782.html
 *
 * @section dns_capabilities 实现能力
 * | 能力 | 覆盖 |
 * |---|---|
 * | 查询/响应编码 | RFC 1035 头部、问题段、常见 RR；OPT 伪记录 |
 * | 域名压缩 | 解码支持反向压缩指针，拒绝前向指针、环、保留标签类型与越界 |
 * | 传输 | UDP + TC 截断 TCP 重试；同步/异步 TCP 复用、DoT、DoH（HTTP/2 优先，HTTP/1.1 回退） |
 * | 区域传输 | AXFR（RFC 5936）与 IXFR（RFC 1995），TCP/DoT 多消息分帧 |
 * | 缓存 | 记录最小 TTL、配置上限与 RFC 2308 NXDOMAIN/NODATA 负缓存 |
 * | 记录类型 | A、AAAA、NS、CNAME、SOA、PTR、MX、TXT、SRV、NAPTR、CAA、TLSA、SVCB/HTTPS、DNSKEY、DS、RRSIG、NSEC；NSEC3 由验证器内部解析 |
 * | EDNS 选项 | 通用 code/data 解析；ECS/Cookie/Padding 构造器；ECS 参与缓存键，Cookie 支持生命周期与 BADCOOKIE 重试 |
 * | 名称策略 | search_domains、ndots、hosts 文件（A/AAAA） |
 * | 上游 | 主服务器 + `servers` 同步故障切换；`iterative` 根提示迭代与 bailiwick 校验 |
 * | DNSSEC | 本地 RRSIG/DNSKEY/DS 链验证、AD 置位；NSEC/NSEC3 认证拒绝、opt-out 与超大迭代 |
 * | 安全 | 0x20 大小写随机化、随机 TXID、源端口轮换 |
 *
 * @section dns_message_structure DNS 消息结构
 * 根据 RFC 1035 §4.1，DNS 消息由以下部分组成：
 *
 * | 部分           | 大小       | 说明                                           |
 * |----------------|------------|------------------------------------------------|
 * | Header         | 12 字节    | 包含 ID、标志位、各段计数                       |
 * | Question       | 可变       | 查询的域名、类型、类                           |
 * | Answer         | 可变       | 回答的资源记录                                 |
 * | Authority      | 可变       | 指向权威名称服务器的资源记录                   |
 * | Additional     | 可变       | 附加信息记录（如 EDNS0）                       |
 *
 * **头部标志位**（RFC 1035 §4.1.1）：
 * | 位偏移 | 名称  | 说明                                                         |
 * |--------|-------|--------------------------------------------------------------|
 * | 0      | QR    | 0=查询，1=响应                                                |
 * | 1-4    | OPCODE| 操作码：0=QUERY, 1=IQUERY, 2=STATUS, 4=NOTIFY, 5=UPDATE      |
 * | 5      | AA    | 权威回答                                                      |
 * | 6      | TC    | 截断标志（响应被截断，需使用 TCP 重试）                       |
 * | 7      | RD    | 期望递归查询                                                  |
 * | 8      | RA    | 递归可用                                                      |
 * | 9-11   | Z     | 保留位（必须为0）                                             |
 * | 12-15  | RCODE | 响应码：0=无错误, 1=格式错误, 2=服务器失败, 3=名称错误等      |
 *
 * @section dns_record_types DNS 记录类型
 * 根据 IANA DNS 参数注册表，本模块支持以下常见记录类型：
 *
 * | 类型   | 值  | RFC 引用      | 说明                                   |
 * |--------|-----|---------------|----------------------------------------|
 * | A      | 1   | RFC 1035      | 主机地址（IPv4）                       |
 * | NS     | 2   | RFC 1035      | 权威名称服务器                         |
 * | CNAME  | 5   | RFC 1035      | 规范名称（别名）                       |
 * | SOA    | 6   | RFC 1035      | 授权区域起始                           |
 * | PTR    | 12  | RFC 1035      | 域名指针（反向查询）                   |
 * | MX     | 15  | RFC 1035      | 邮件交换                               |
 * | TXT    | 16  | RFC 1035      | 文本字符串                             |
 * | AAAA   | 28  | RFC 3596      | IPv6 地址                              |
 * | SRV    | 33  | RFC 2782      | 服务定位器                             |
 *
 * @section dns_opcodes 操作码与响应码
 * **操作码（OPCODE）**（RFC 1035 §4.1.1，RFC 1996，RFC 2136）：
 * | 值 | 名称     | 说明                     |
 * |----|----------|--------------------------|
 * | 0  | QUERY    | 标准查询                 |
 * | 1  | IQUERY   | 反向查询（已废弃）       |
 * | 2  | STATUS   | 服务器状态请求           |
 * | 4  | NOTIFY   | 区域变更通知             |
 * | 5  | UPDATE   | 动态更新                 |
 *
 * **响应码（RCODE）**（RFC 1035 §4.1.1，RFC 6891 扩展）：
 * | 值 | 名称             | 说明                           |
 * |----|------------------|--------------------------------|
 * | 0  | NoError          | 无错误                         |
 * | 1  | FormErr          | 格式错误                       |
 * | 2  | ServFail         | 服务器失败                     |
 * | 3  | NXDomain         | 不存在的域名                   |
 * | 4  | NotImp           | 未实现                         |
 * | 5  | Refused          | 拒绝查询                       |
 *
 * @section dns_classes 查询类（CLASS）
 * 根据 RFC 1035 §3.2.4：
 * | 值  | 名称     | 说明               |
 * |-----|----------|--------------------|
 * | 1   | IN       | Internet（最常用） |
 * | 3   | CH       | CHAOS 类           |
 * | 4   | HS       | Hesiod             |
 * | 255 | ANY      | 任何类（通配）     |
 *
 * @section dns_transport DNS 传输协议
 * 根据 RFC 1035 §4.2 和 RFC 7766：
 * - **UDP**：默认传输协议，消息大小限制为 512 字节（EDNS0 可扩展）
 * - **TCP**：当响应被截断（TC 标志置位）或消息超过 UDP 限制时自动切换
 * - **本实现**：优先使用 UDP，若响应截断则自动通过 TCP 重试
 *
 * @section dns_caching DNS 缓存机制
 * 根据 RFC 1035 §7.2 的 TTL 规范：
 * - 每条资源记录包含 TTL（生存时间，秒）
 * - 缓存条目按记录的 TTL 值过期
 * - 本实现支持自定义缓存 TTL 上限（默认 300 秒）
 * - 缓存条目在查询前检查有效期，过期后自动刷新
 *
 * @section reverse_dns 反向 DNS 查询
 * 根据 RFC 1035 §3.5，PTR 记录用于 IP 地址到域名的映射：
 * - IPv4 地址转换为特殊域名：`x.x.x.x.in-addr.arpa`
 * - 例如 IP `8.8.8.8` 查询 `8.8.8.8.in-addr.arpa` 的 PTR 记录
 *
 * @note DNS 消息使用大端字节序编码，本实现自动处理字节序转换。
 *       对于超过 512 字节的 UDP 响应，建议启用 EDNS0 或依赖 TCP 自动切换机制。
 *
 * @warning 缓存 TTL 应根据实际业务需求设置，过长的 TTL 可能导致 IP 变更后无法及时更新。
 *          反向查询（PTR）并非所有 IP 地址都有对应的记录。
 *
 * @see https://www.iana.org/assignments/dns-parameters/dns-parameters.xhtml
 * @see https://www.rfc-editor.org/rfc/rfc1034.html
 * @see https://www.rfc-editor.org/rfc/rfc1035.html
 * @see https://developers.google.com/speed/public-dns
 * @see https://www.cloudflare.com/learning/dns/what-is-dns/
 * @{
 */

/**
 * @enum dns_opcode
 * @brief DNS 操作码枚举
 */
enum class dns_opcode : uint8_t {
    query = 0,  ///< 标准查询
    iquery = 1, ///< 反向查询
    status = 2, ///< 服务器状态请求
    notify = 4, ///< 区域通知
    update = 5  ///< 区域更新
};

/**
 * @enum dns_class
 * @brief DNS 查询类枚举
 */
enum class dns_class : uint16_t {
    internet = 1, ///< Internet (IN)
    chaos = 3,    ///< CHAOS
    hesiod = 4,   ///< Hesiod
    any = 255     ///< 任何类
};

/**
 * @enum dns_response
 * @brief DNS 响应码枚举
 */
enum class dns_response : uint8_t {
    non_error = 0,       ///< 无错误，查询成功
    format_error = 1,    ///< 格式错误，服务器无法解析查询
    server_failure = 2,  ///< 服务器失败，无法处理查询
    name_error = 3,      ///< 名称错误，域名不存在
    not_implemented = 4, ///< 未实现，服务器不支持该查询类型
    refused = 5          ///< 拒绝，服务器拒绝执行查询
};

/**
 * @struct dns_record
 * @brief DNS资源记录结构
 */
struct NEFORCE_API dns_record {
    /**
     * @enum raw
     * @brief DNS 记录类型枚举
     */
    enum raw : uint16_t {
        A = 1,       ///< IPv4 地址记录
        NS = 2,      ///< 名称服务器记录
        CNAME = 5,   ///< 规范名称记录
        SOA = 6,     ///< 授权开始记录
        PTR = 12,    ///< 指针记录
        MX = 15,     ///< 邮件交换记录
        TXT = 16,    ///< 文本记录
        AAAA = 28,   ///< IPv6 地址记录
        SRV = 33,    ///< 服务定位记录
        NAPTR = 35,  ///< 命名权威指针记录
        DS = 43,     ///< 委派签名记录
        RRSIG = 46,  ///< 资源记录签名
        NSEC = 47,   ///< 下一安全记录
        DNSKEY = 48, ///< DNS 公钥记录
        TLSA = 52,   ///< TLS 证书关联记录
        SVCB = 64,   ///< 服务绑定记录
        HTTPS = 65,  ///< HTTPS 服务绑定记录
        CAA = 257    ///< 证书颁发机构授权记录
    };

    string name;          ///< 记录名称
    string data;          ///< 记录数据
    byte_vector rdata;    ///< 规范化 RDATA
    seconds ttl;          ///< 生存时间
    raw type{raw::A};     ///< 记录类型
    dns_class class_type; ///< 查询类

    dns_record();

    /**
     * @brief 构造函数
     * @param n 记录名称
     * @param t 记录类型
     * @param c 查询类
     * @param ttl_val 生存时间
     * @param d 记录数据
     */
    dns_record(string n, raw t, dns_class c, uint32_t ttl_val, string d);
};


/**
 * @struct dns_edns_option
 * @brief EDNS0 选项
 */
struct dns_edns_option {
    uint16_t code{0}; ///< 选项代码
    byte_vector data; ///< 选项数据
};

/**
 * @struct dns_query_result
 * @brief DNS查询结果结构
 */
struct dns_query_result {
    vector<dns_record> answers;                          ///< 答案记录
    vector<dns_record> authorities;                      ///< 权威记录
    vector<dns_record> additional;                       ///< 附加记录
    milliseconds query_time;                             ///< 查询耗时
    dns_response response_code{dns_response::non_error}; ///< 响应码
    uint8_t extended_rcode{0};                           ///< 扩展响应码
    uint16_t udp_payload_size{512};                      ///< 服务器支持的UDP载荷大小
    uint8_t edns_version{0};                             ///< EDNS版本号
    vector<dns_edns_option> edns_options;                ///< EDNS0 选项列表
    bool dnssec_ok{false};                               ///< 服务器支持DNSSEC
    bool authoritative{false};                           ///< 权威应答
    bool truncated{false};                               ///< 响应是否被截断
    bool recursive_available{false};                     ///< 递归查询是否可用
    bool authenticated_data{false};                      ///< 上游已通过 DNSSEC 验证
    bool checking_disabled{false};                       ///< 请求/响应关闭 DNSSEC 检查

    /**
     * @brief 检查查询是否成功
     * @return 成功返回true
     */
    NEFORCE_NODISCARD bool is_success() const noexcept { return full_rcode() == 0; }

    /**
     * @brief 获取完整响应码
     * @return 12位完整响应码
     */
    NEFORCE_NODISCARD uint16_t full_rcode() const noexcept {
        return static_cast<uint16_t>(response_code) | (static_cast<uint16_t>(extended_rcode) << 4);
    }
};

/**
 * @struct dns_header
 * @brief DNS消息头部结构
 */
struct dns_header {
    uint16_t id = 0;      ///< 消息ID
    uint16_t flags = 0;   ///< 标志位
    uint16_t qdcount = 0; ///< 问题计数
    uint16_t ancount = 0; ///< 答案计数
    uint16_t nscount = 0; ///< 权威计数
    uint16_t arcount = 0; ///< 附加计数
};


/**
 * @namespace edns
 * @brief EDNS0 协议常量
 *
 * EDNS0 (Extension Mechanisms for DNS) 扩展了 DNS 消息的 UDP 载荷大小、响应码位数和可选功能。
 */
namespace edns {
    NEFORCE_INLINE17 constexpr uint16_t opt_type = 41;              ///< OPT 伪资源记录类型
    NEFORCE_INLINE17 constexpr uint16_t default_udp_payload = 1232; ///< 默认 UDP 载荷大小
    NEFORCE_INLINE17 constexpr uint16_t max_udp_payload = 4096;     ///< 最大 UDP 载荷大小
    NEFORCE_INLINE17 constexpr uint8_t version = 0;                 ///< EDNS 版本号
    NEFORCE_INLINE17 constexpr uint8_t ext_rcode_shift = 24;        ///< 扩展 RCODE 在 TTL 字段中的偏移
    NEFORCE_INLINE17 constexpr uint8_t version_shift = 16;          ///< EDNS 版本在 TTL 字段中的偏移
    NEFORCE_INLINE17 constexpr uint16_t do_bit = 0x8000;            ///< DNSSEC OK 标志位
    NEFORCE_INLINE17 constexpr uint8_t max_udp_retries = 2;         ///< UDP 最大重试次数
    NEFORCE_INLINE17 constexpr seconds negative_cache_ttl{30};      ///< 否定缓存 TTL
    NEFORCE_INLINE17 constexpr uint16_t client_subnet = 8;          ///< EDNS Client Subnet
    NEFORCE_INLINE17 constexpr uint16_t cookie = 10;                ///< DNS Cookie
    NEFORCE_INLINE17 constexpr uint16_t padding = 12;               ///< EDNS Padding

    /**
     * @brief 构造 EDNS Client Subnet 选项
     * @param address IPv4 或 IPv6 地址
     * @param source_prefix 源前缀长度
     * @return EDNS 选项
     * @throws dns_exception 地址或前缀无效时抛出
     */
    NEFORCE_API dns_edns_option make_client_subnet(string_view address, uint8_t source_prefix);

    /**
     * @brief 构造 DNS Cookie 选项
     * @param client_cookie 8 字节客户端 Cookie
     * @param server_cookie 可选的 8–32 字节服务端 Cookie
     * @return EDNS 选项
     * @throws dns_exception Cookie 长度无效时抛出
     */
    NEFORCE_API dns_edns_option make_cookie(const byte_vector& client_cookie, const byte_vector& server_cookie = {});

    /**
     * @brief 构造 EDNS Padding 选项
     * @param size 填充字节数（全零）
     * @return EDNS 选项
     */
    NEFORCE_API dns_edns_option make_padding(size_t size);
} // namespace edns


/**
 * @struct dns_srv_record
 * @brief DNS SRV资源记录
 */
struct NEFORCE_API dns_srv_record {
    uint16_t priority{0}; ///< 优先级，越低越优先
    uint16_t weight{0};   ///< 权重
    uint16_t port{0};     ///< 服务端口号
    string target;        ///< 目标主机名

    dns_srv_record();
    dns_srv_record(uint16_t prio, uint16_t w, uint16_t p, string t);
};

/**
 * @struct dns_soa_record
 * @brief DNS SOA（Start of Authority）资源记录
 */
struct NEFORCE_API dns_soa_record {
    string mname;       ///< 主名称服务器
    string rname;       ///< 管理员邮箱
    uint32_t serial{0}; ///< 区域序列号
    seconds refresh{0}; ///< 刷新间隔
    seconds retry{0};   ///< 重试间隔
    seconds expire{0};  ///< 过期时间
    seconds minimum{0}; ///< 最小 TTL

    dns_soa_record();
};

/** @} */ // DNS

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_DNS_DNS_MESSAGE_HPP__
