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
#include "NeForce/core/utility/optional.hpp"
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
class NEFORCE_API dns_exception final : public network_exception {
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
    NEFORCE_NODISCARD exception* clone() const override { return new dns_exception(*this); }
    NEFORCE_NORETURN void rethrow() const override { throw *this; }
};

/** @} */ // Exceptions

/**
 * @defgroup DNS DNS
 * @brief DNS组件
 *
 * 本模块提供完整的 DNS 报文构建/解析、存根与迭代解析（可选 RFC 9156 QNAME 最小化）、
 * LRU/TTL/负缓存与 serve-stale、系统 DNS 配置与上游健康池、UDP/TCP、同步/异步 DoT 与 DoH（HTTP/2 连接复用）、
 * DNSSEC 本地验证与 RFC 5011 信任锚、AXFR/IXFR + TSIG、 RFC 2136 UPDATE / RFC 1996 NOTIFY。
 *
 * @section standards 对齐的国际标准
 *
 * **DNS 核心协议规范：**
 * - **IETF STD 13 / RFC 1034**：域名 — 概念与设施
 *   https://www.rfc-editor.org/rfc/rfc1034.html
 * - **IETF STD 13 / RFC 1035**：域名 — 实现与规范
 *   https://www.rfc-editor.org/rfc/rfc1035.html
 * - **IETF RFC 2181**：DNS 规范的澄清（含 TTL 范围）
 * - **IETF RFC 2308**：DNS 查询的否定缓存
 *
 * **DNS 扩展与更新：**
 * - **IETF RFC 6891**：DNS 扩展机制 (EDNS0)
 *   https://www.rfc-editor.org/rfc/rfc6891.html
 * - **IETF RFC 7871**：EDNS Client Subnet
 *   https://www.rfc-editor.org/rfc/rfc7871.html
 * - **IETF RFC 7873 / RFC 9018**：DNS Cookies 与其互操作
 * - **IETF RFC 7830**：EDNS Padding
 * - **IETF RFC 2136**：DNS 动态更新
 *   https://www.rfc-editor.org/rfc/rfc2136.html
 * - **IETF RFC 1996**：区域变更通知 (NOTIFY)
 *   https://www.rfc-editor.org/rfc/rfc1996.html
 *
 * **DNS 记录类型定义：**
 * - **IANA DNS Parameters Registry**：DNS 参数注册表
 *   https://www.iana.org/assignments/dns-parameters/dns-parameters.xhtml
 * - **IETF RFC 2782**：SRV 记录与 priority/weight 选择
 * - **IETF RFC 3596**：AAAA 记录
 * - **IETF RFC 7505**：空 MX 记录
 * - **IETF RFC 9460**：SVCB / HTTPS 服务绑定
 * - **IETF RFC 8659**：CAA 记录
 *
 * **DNS 传输协议：**
 * - **IETF RFC 7766**：DNS over TCP 实现要求
 *   https://www.rfc-editor.org/rfc/rfc7766.html
 * - **IETF RFC 7858**：DNS over TLS
 *   https://www.rfc-editor.org/rfc/rfc7858.html
 * - **IETF RFC 8484**：DNS over HTTPS (DoH)
 *   https://www.rfc-editor.org/rfc/rfc8484.html
 * - **IETF RFC 8305**：Happy Eyeballs v2
 *
 * **DNSSEC：**
 * - **IETF RFC 4033 / 4034 / 4035**：DNSSEC 简介、资源记录与协议修改
 * - **IETF RFC 5011**：DNSSEC 信任锚自动更新
 * - **IETF RFC 5155**：NSEC3 哈希认证拒绝
 * - **IETF RFC 5702 / 6605 / 8080**：RSA、ECDSA、Ed25519/Ed448
 * - **IETF RFC 8767**：serve-stale
 * - **IETF RFC 8945**：TSIG
 * - **IETF RFC 9156**：QNAME 最小化
 *
 * **区域传输与本地名称：**
 * - **IETF RFC 5936**：AXFR
 * - **IETF RFC 1995**：IXFR
 * - **IETF RFC 6761**：localhost 特殊用途域名
 *
 * @section dns_capabilities 实现能力
 * | 能力 | 覆盖 |
 * |---|---|
 * | 报文/记录 API | 完整 `dns_message` 创建/解析/序列化、任意 section/opcode、`RAW_RR`、未知类型与最大名称边界 |
 * | 解析严格性 | 压缩指针环/前向/越界/保留标签拒绝，OPT 仅 ADDITIONAL 且唯一，TTL 高位归零，SVCB 参数有序，CAA Tag/Value 校验 |
 * | 传输 | UDP/TCP、TC 回退、同步/异步 DoT（会话恢复/TFO/空闲池）、DoH（HTTP/1.1 chunked、HTTP/2 同步/异步连接复用/HPACK/流控） |
 * | 缓存 | LRU 容量、TTL、RFC 2308 正/负缓存、RFC 8767 serve-stale、prefetch、ECS 精确隔离与 scope 安全 |
 * | EDNS | ECS/Cookie/Padding、扩展 RCODE、FORMERR/NOTIMP 无 EDNS 回退与服务器能力缓存 |
 * | Cookie | 客户端生命周期、BADCOOKIE 重试、server cookie 轮换保留/无新 cookie 清理 |
 * | 记录类型 | A、AAAA、NS、CNAME、SOA、PTR、HINFO、MX、TXT、SIG、SRV、NAPTR、DS、SSHFP、RRSIG、NSEC、DNSKEY、NSEC3、NSEC3PARAM、TLSA、SVCB/HTTPS、URI、CAA、ANY |
 * | 名称策略 | search_domains、ndots、hosts 多地址、`localhost.`/`*.localhost.`、系统 resolv.conf/注册表、sortlist |
 * | 上游 | 主/备服务器、健康评分、隔离/探测、动态超时、rotate，非零 RCODE/空 NOERROR 切换 |
 * | DNSSEC | RRSIG/DNSKEY/DS 链、AD、NSEC/NSEC3、opt-out、aggressive cache、Ed448、RFC 5011 |
 * | 区域传输 | AXFR/IXFR、TCP/DoT、TSIG（md5/sha1/sha256/sha512）、流式回调、IXFR 回退、总 deadline |
 * | 动态更新 | RFC 2136 Zone/Prerequisite/Update，RFC 1996 NOTIFY，UDP/TCP |
 * | 服务选择 | RFC 2782 SRV priority/weight 排序与 `select_srv` |
 * | 并发 | 内置 reactor/coroutine，`set_context`/`poll`/`post` 供外部事件循环驱动，异步 DoH/DoT 连接池 |
 * | 安全 | 0x20 大小写随机化、随机 TXID、源端口轮换、TSIG、严格报文校验 |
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
 * | 9      | Z     | 保留位                                                      |
 * | 10     | AD    | 数据已通过 DNSSEC 验证（RFC 4035）                            |
 * | 11     | CD    | 关闭 DNSSEC 检查（RFC 4035）                                  |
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
 * | NAPTR  | 35  | RFC 3403      | 命名权威指针                           |
 * | DS     | 43  | RFC 4034      | 委派签名                               |
 * | SSHFP  | 44  | RFC 4255      | SSH 主机密钥指纹                       |
 * | RRSIG  | 46  | RFC 4034      | 资源记录签名                           |
 * | NSEC   | 47  | RFC 4034      | 下一安全记录                           |
 * | DNSKEY | 48  | RFC 4034      | DNS 公钥                               |
 * | NSEC3  | 50  | RFC 5155      | 哈希认证拒绝                           |
 * | NSEC3PARAM | 51 | RFC 5155   | NSEC3 参数                             |
 * | TLSA   | 52  | RFC 6698      | TLS 证书关联                           |
 * | SVCB   | 64  | RFC 9460      | 服务绑定                               |
 * | HTTPS  | 65  | RFC 9460      | HTTPS 服务绑定                         |
 * | URI    | 256 | RFC 7553      | URI 映射                               |
 * | CAA    | 257 | RFC 8659      | 证书颁发机构授权                       |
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
 * | 254 | NONE     | 动态更新删除/不存在 |
 * | 255 | ANY      | 任何类（通配）     |
 *
 * @section dns_transport DNS 传输协议
 * 根据 RFC 1035 §4.2、RFC 7766、RFC 7858 与 RFC 8484：
 * - **UDP**：默认传输，传统 512 字节上限，EDNS0 可协商更大载荷
 * - **TCP**：TC 截断或超过 UDP 限制时自动回退，支持长度分帧与连接复用
 * - **DoT**：TLS + ALPN，支持 SNI/证书校验、TLS 会话恢复与 TCP Fast Open
 * - **DoH**：HTTP/1.1 chunked 与 HTTP/2 HPACK、流控、连接复用
 * - **本实现**：优先 UDP，截断自动 TCP，可显式选择 TCP/DoT/DoH
 *
 * @section dns_caching DNS 缓存机制
 * 根据 RFC 2181、RFC 2308 与 RFC 8767：
 * - 每条资源记录包含 TTL，最高位为 1 的非法 TTL 按 0 处理
 * - 缓存使用 LRU 容量上限，并可配置 TTL 上限
 * - NXDOMAIN/NODATA 使用 SOA TTL 与 MINIMUM 的较小值，无 SOA 的 NODATA 不缓存
 * - `serve_stale` 在上游失败时可在窗口内返回过期数据并标记 `stale`
 * - ECS 响应 scope>0 时不写入无 ECS 的全局键，避免跨客户端串缓存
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
    none = 254,   ///< NONE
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
        RAW_RR = 0,      ///< 未知/原始记录占位，真实类型由 @c wire_type 携带
        A = 1,           ///< IPv4 地址记录
        NS = 2,          ///< 名称服务器记录
        CNAME = 5,       ///< 规范名称记录
        SOA = 6,         ///< 授权开始记录
        PTR = 12,        ///< 指针记录
        HINFO = 13,      ///< 主机信息记录
        MX = 15,         ///< 邮件交换记录
        TXT = 16,        ///< 文本记录
        SIG = 24,        ///< 签名记录
        AAAA = 28,       ///< IPv6 地址记录
        SRV = 33,        ///< 服务定位记录
        NAPTR = 35,      ///< 命名权威指针记录
        DS = 43,         ///< 委派签名记录
        SSHFP = 44,      ///< SSH 主机密钥指纹记录
        RRSIG = 46,      ///< 资源记录签名
        NSEC = 47,       ///< 下一安全记录
        DNSKEY = 48,     ///< DNS 公钥记录
        NSEC3 = 50,      ///< NSEC3 哈希认证拒绝记录
        NSEC3PARAM = 51, ///< NSEC3 参数记录
        TLSA = 52,       ///< TLS 证书关联记录
        SVCB = 64,       ///< 服务绑定记录
        HTTPS = 65,      ///< HTTPS 服务绑定记录
        ANY = 255,       ///< 任意类型
        URI = 256,       ///< URI 记录
        CAA = 257        ///< 证书颁发机构授权记录
    };

    string name;                               ///< 记录名称
    string data;                               ///< 记录数据的人类可读表示，未知类型为十六进制
    byte_vector rdata;                         ///< 规范化 RDATA
    seconds ttl{0};                            ///< 生存时间
    raw type{raw::A};                          ///< 记录类型
    uint16_t wire_type{0};                     ///< 线上类型编号，0 表示使用 type 的值
    dns_class class_type{dns_class::internet}; ///< 查询类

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

    /**
     * @brief 获取实际的线上类型编号
     * @return wire_type 非 0 时返回 wire_type，否则返回 type 的转换值
     */
    NEFORCE_NODISCARD uint16_t effective_type() const noexcept;

    /**
     * @brief 构造一条携带原始 RDATA 的资源记录
     * @param n 记录名称
     * @param type 线上类型编号
     * @param c 查询类
     * @param ttl 生存时间
     * @param rdata 原始 RDATA 字节，不得包含压缩名称
     * @return 记录对象，type 为 RAW_RR 且 wire_type 为给定类型
     */
    static dns_record raw_record(string n, uint16_t type, dns_class c, seconds ttl, byte_vector rdata);

    /**
     * @brief 序列化一条资源记录
     * @param record 待序列化的记录
     * @return 记录在报文中的完整字节表示
     * @throws dns_exception 记录名称非法、RDATA 过长或文本数据无法转换时抛出
     */
    static byte_vector serialize_record(const dns_record& record);
};

/**
 * @struct dns_question
 * @brief DNS 问题段条目
 */
struct NEFORCE_API dns_question {
    string name;                           ///< 查询域名
    dns_record::raw type{dns_record::A};   ///< 查询类型
    dns_class qclass{dns_class::internet}; ///< 查询类
};

/**
 * @enum dns_section
 * @brief DNS 消息段标识
 */
enum class dns_section : uint8_t {
    question = 0,  ///< 问题段
    answer = 1,    ///< 回答段
    authority = 2, ///< 权威段
    additional = 3 ///< 附加段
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
 * @struct records
 * @brief 常见资源记录 RDATA 的强类型解析
 */
struct records {
    ~records() = delete;

    /**
     * @struct hinfo
     * @brief HINFO 记录内容
     */
    struct NEFORCE_API hinfo {
        string cpu; ///< CPU 描述
        string os;  ///< 操作系统描述
    };

    /**
     * @brief 解析 HINFO 记录
     * @param record 记录对象
     * @return HINFO 内容
     * @throws dns_exception RDATA 不是两个合法字符字符串时抛出
     */
    static NEFORCE_API hinfo parse_hinfo(const dns_record& record);

    /**
     * @struct sshfp
     * @brief SSHFP 记录内容
     */
    struct NEFORCE_API sshfp {
        uint8_t algorithm{0};        ///< 公钥算法（1=RSA，2=DSA，4=ECDSA）
        uint8_t fingerprint_type{0}; ///< 指纹类型（1=SHA-1，2=SHA-256）
        string fingerprint;          ///< 小写十六进制指纹
    };

    /**
     * @brief 解析 SSHFP 记录
     * @param record 记录对象
     * @return SSHFP 内容
     * @throws dns_exception RDATA 长度不足时抛出
     */
    static NEFORCE_API sshfp parse_sshfp(const dns_record& record);

    /**
     * @struct uri
     * @brief URI 记录内容
     */
    struct NEFORCE_API uri {
        uint16_t priority{0}; ///< 优先级，数值越小越优先
        uint16_t weight{0};   ///< 权重
        string target;        ///< URI 目标字符串
    };

    /**
     * @brief 解析 URI 记录
     * @param record 记录对象
     * @return URI 内容
     * @throws dns_exception RDATA 长度不足时抛出
     */
    static NEFORCE_API uri parse_uri(const dns_record& record);

    /**
     * @struct nsec3
     * @brief NSEC3 记录内容
     */
    struct NEFORCE_API nsec3 {
        uint8_t hash_algorithm{0}; ///< 哈希算法（1=SHA-1）
        uint8_t flags{0};          ///< 标志位，0x01 表示 opt-out
        uint16_t iterations{0};    ///< 额外哈希迭代次数
        string salt;               ///< 小写十六进制盐值，空表示零长度
        string next;               ///< 小写十六进制的下一个哈希拥有者名称
        byte_vector bitmap;        ///< 类型位图原始字节
    };

    /**
     * @brief 解析 NSEC3 记录
     * @param record 记录对象
     * @return NSEC3 内容
     * @throws dns_exception 盐值、下一哈希或长度字段越界时抛出
     */
    static NEFORCE_API nsec3 parse_nsec3(const dns_record& record);

    /**
     * @struct nsec3param
     * @brief NSEC3PARAM 记录内容
     */
    struct NEFORCE_API nsec3param {
        uint8_t hash_algorithm{0}; ///< 哈希算法
        uint8_t flags{0};          ///< 标志位
        uint16_t iterations{0};    ///< 额外哈希迭代次数
        string salt;               ///< 小写十六进制盐值，空表示零长度
    };

    /**
     * @brief 解析 NSEC3PARAM 记录
     * @param record 记录对象
     * @return NSEC3PARAM 内容
     * @throws dns_exception 长度字段越界或存在多余字节时抛出
     */
    static NEFORCE_API nsec3param parse_nsec3param(const dns_record& record);

    /**
     * @struct sig
     * @brief SIG/RRSIG 记录的基本字段
     */
    struct NEFORCE_API sig {
        uint16_t type_covered{0}; ///< 被签名的记录类型
        uint8_t algorithm{0};     ///< 签名算法
        uint8_t labels{0};        ///< 原始所有者名称的标签数
        uint32_t original_ttl{0}; ///< 原始 TTL
        uint32_t expiration{0};   ///< 签名过期时间，Unix 时间戳
        uint32_t inception{0};    ///< 签名生效时间，Unix 时间戳
        uint16_t key_tag{0};      ///< 签名密钥标签
        string signer;            ///< 签名者名称
        byte_vector signature;    ///< 签名原始字节
    };

    /**
     * @brief 解析 SIG 或 RRSIG 记录的基本字段
     * @param record 记录对象，类型应为 dns_record::SIG 或 dns_record::RRSIG
     * @return 签名基本字段
     * @throws dns_exception RDATA 过短、签名者名称非法或截断时抛出
     */
    static NEFORCE_API sig parse_sig(const dns_record& record);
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
    bool stale{false};                                   ///< 是否来自过期缓存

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
 * @struct dns_parse_options
 * @brief DNS 消息解析选项
 */
struct dns_parse_options {
    optional<uint16_t> check_id;        ///< 非空时要求消息 ID 与其相等
    optional<string> expected_question; ///< 非空时要求首个问题名称与其相等
};

/**
 * @class dns_message
 * @brief 可读写的 DNS 报文
 *
 * 以结构化字段表示 RFC 1035 定义的 DNS 消息，并负责报文与字段之间的双向转换。
 * 支持 QUERY、IQUERY、STATUS、NOTIFY 与 UPDATE 操作码，对 UPDATE 仅提供与 QUERY 相同的段级编码/解析能力。
 */
class NEFORCE_API dns_message {
public:
    uint16_t id{0};                              ///< 消息 ID
    bool qr{false};                              ///< QR 位，false 为查询，true 为响应
    dns_opcode opcode{dns_opcode::query};        ///< 操作码
    bool aa{false};                              ///< AA 位，权威回答
    bool tc{false};                              ///< TC 位，响应被截断
    bool rd{false};                              ///< RD 位，期望递归
    bool ra{false};                              ///< RA 位，递归可用
    bool ad{false};                              ///< AD 位，数据已通过 DNSSEC 验证
    bool cd{false};                              ///< CD 位，关闭 DNSSEC 检查
    dns_response rcode{dns_response::non_error}; ///< 响应码低 4 位
    uint8_t extended_rcode{0};                   ///< EDNS 扩展响应码高 8 位
    vector<dns_question> questions;              ///< 问题段
    vector<dns_record> answers;                  ///< 回答段
    vector<dns_record> authorities;              ///< 权威段
    vector<dns_record> additionals;              ///< 附加段
    bool edns_present{false};                    ///< 是否存在 EDNS OPT 伪记录
    uint16_t edns_udp_payload{0};                ///< EDNS UDP 载荷大小
    uint8_t edns_version{0};                     ///< EDNS 版本号
    bool edns_do{false};                         ///< EDNS DO 位
    vector<dns_edns_option> edns_options;        ///< EDNS 选项列表

    /**
     * @brief 获取完整响应码
     * @return 扩展响应码与低 4 位响应码组合而成的 12 位值
     */
    NEFORCE_NODISCARD uint16_t full_rcode() const noexcept;

    /**
     * @brief 判断是否为响应报文
     * @return QR 位为 true 时返回 true
     */
    NEFORCE_NODISCARD bool is_response() const noexcept;

    /**
     * @brief 添加一个问题
     * @param name 查询域名，末尾点可有可无
     * @param type 查询类型
     * @param qclass 查询类
     */
    void add_question(string name, dns_record::raw type, dns_class qclass = dns_class::internet);

    /**
     * @brief 添加一个问题
     * @param question 问题对象
     */
    void add_question(dns_question question);

    /**
     * @brief 向指定段添加一条资源记录
     * @param section 目标段，question 段使用记录的名称、类型与类构造问题
     * @param record 资源记录
     * @note EDNS 字段请使用 set_edns()
     */
    void add_record(dns_section section, dns_record record);

    /**
     * @brief 设置 EDNS0 OPT 伪记录
     * @param udp_payload UDP 载荷大小
     * @param version EDNS 版本号
     * @param dnssec_ok DO 位
     * @param options EDNS 选项列表
     */
    void set_edns(uint16_t udp_payload = edns::default_udp_payload, uint8_t version = edns::version,
                  bool dnssec_ok = false, vector<dns_edns_option> options = {});

    /**
     * @brief 判断是否存在 EDNS OPT 伪记录
     * @return 存在返回 true
     */
    NEFORCE_NODISCARD bool has_edns() const noexcept { return edns_present; }

    /**
     * @brief 查找 EDNS OPT 伪记录
     * @return 存在时返回合成的 OPT 记录
     */
    NEFORCE_NODISCARD optional<dns_record> find_opt() const;

    /**
     * @brief 从字节流解析 DNS 报文
     * @param data 报文数据
     * @param options 解析选项
     * @return 解析后的消息对象
     * @throws dns_exception 报文截断、名称压缩指针非法、保留标签类型、段计数越界、已知记录 RDATA 非法或选项校验失败时抛出
     */
    static dns_message parse(string_view data, const dns_parse_options& options = {});

    /**
     * @brief 从字节向量解析 DNS 报文
     * @param data 报文数据
     * @param options 解析选项
     * @return 解析后的消息对象
     * @throws dns_exception 报文截断、名称压缩指针非法、保留标签类型、段计数越界、已知记录 RDATA 非法或选项校验失败时抛出
     */
    static dns_message parse(const byte_vector& data, const dns_parse_options& options = {});

    /**
     * @brief 序列化 DNS 报文
     * @return 完整报文字节，不进行名称压缩
     * @throws dns_exception 域名非法、记录 RDATA 超过 65535 字节、段计数溢出或无 OPT 却设置了扩展响应码时抛出
     */
    NEFORCE_NODISCARD byte_vector serialize() const;
};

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
