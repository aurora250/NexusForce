#ifndef NEFORCE_NETWORK_DNS_DNSSEC_HPP__
#define NEFORCE_NETWORK_DNS_DNSSEC_HPP__

/**
 * @file dnssec.hpp
 * @brief DNSSEC 验证组件
 *
 * 提供 DNSKEY/DS/RRSIG 记录解析、密钥标签计算、DS 摘要校验与 RSA/ECDSA/Ed25519/Ed448 签名验证，
 * 并基于可注入的上游查询回调完成从信任锚到目标区域的逐级验证。
 *
 * @section dnssec_standards 对齐的国际标准
 * - **RFC 4033**：DNS 安全简介与需求
 *   https://www.rfc-editor.org/rfc/rfc4033.html
 * - **RFC 4034**：DNS 安全资源记录
 *   https://www.rfc-editor.org/rfc/rfc4034.html
 * - **RFC 4035**：DNS 安全协议修改
 *   https://www.rfc-editor.org/rfc/rfc4035.html
 * - **RFC 5155**：NSEC3 哈希认证拒绝
 *   https://www.rfc-editor.org/rfc/rfc5155.html
 * - **RFC 5702**：RSA/SHA-256 与 RSA/SHA-512
 *   https://www.rfc-editor.org/rfc/rfc5702.html
 * - **RFC 6605**：ECDSA P-256/P-384
 *   https://www.rfc-editor.org/rfc/rfc6605.html
 * - **RFC 8080**：Ed25519 与 Ed448
 *   https://www.rfc-editor.org/rfc/rfc8080.html
 */

#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/string/string.hpp"
#include "NeForce/core/time/datetime.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/dns/dns_message.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

/**
 * @addtogroup DNS DNS
 * @{
 */

/**
 * @struct dnssec_dnskey
 * @brief 解析后的 DNSKEY 记录=
 */
struct dnssec_dnskey {
    uint16_t flags{0};      ///< 标志位（bit 7 = ZONE，bit 15 = SEP）
    uint8_t protocol{3};    ///< 协议号，必须为 3
    uint8_t algorithm{0};   ///< 签名算法
    byte_vector public_key; ///< 公钥字节
    uint16_t key_tag{0};    ///< 密钥标签

    /**
     * @brief 是否为区域密钥
     * @return 是返回 true
     */
    NEFORCE_NODISCARD bool zone_key() const noexcept { return (flags & 0x0100) != 0; }

    /**
     * @brief 是否为安全入口点密钥
     * @return 是返回 true
     */
    NEFORCE_NODISCARD bool secure_entry_point() const noexcept { return (flags & 0x0001) != 0; }
};

/**
 * @struct dnssec_ds
 * @brief 解析后的 DS 记录
 */
struct dnssec_ds {
    uint16_t key_tag{0};    ///< 被引用 DNSKEY 的密钥标签
    uint8_t algorithm{0};   ///< 被引用 DNSKEY 的算法
    uint8_t digest_type{0}; ///< 摘要类型（1=SHA-1，2=SHA-256，4=SHA-384）
    byte_vector digest;     ///< 摘要字节
};

/**
 * @struct dnssec_rrsig
 * @brief 解析后的 RRSIG 记录
 */
struct dnssec_rrsig {
    uint16_t type_covered{0};  ///< 覆盖的 RRset 类型
    uint8_t algorithm{0};      ///< 签名算法
    uint8_t labels{0};         ///< 原始所有者名称的标签数
    timestamp original_ttl{0}; ///< 原始 TTL
    timestamp expiration{0};   ///< 过期时间
    timestamp inception{0};    ///< 生效时间
    uint16_t key_tag{0};       ///< 签名密钥标签
    string signer;             ///< 签名者区域名称
    byte_vector signature;     ///< 签名字节
};

/**
 * @struct dnssec_validation
 * @brief DNSSEC 验证结论
 */
struct dnssec_validation {
    bool secure{false}; ///< 是否已通过本地链验证
    bool bogus{false};  ///< 是否存在可证明的签名/链失败
    string reason;      ///< 不安全或失败的原因
};

/**
 * @class dns_trust_anchor_store
 * @brief 信任锚状态机
 *
 * 跟踪 DNSKEY 信任锚的 add/remove hold-down 状态。
 * 观察到的 SEP+ZONE 密钥在连续 hold-down 后转为有效锚，带 REVOKE 位的有效锚在 remove hold-down 后移除。
 */
class NEFORCE_API dns_trust_anchor_store {
public:
    /**
     * @enum anchor_state
     * @brief 信任锚状态
     */
    enum class anchor_state : uint8_t {
        add_pending,    ///< 等待加入 hold-down
        valid,          ///< 有效信任锚
        remove_pending, ///< 等待撤销 hold-down
        removed         ///< 已移除
    };

private:
    struct impl;
    unique_ptr<impl> impl_;

public:
    ~dns_trust_anchor_store();

    /**
     * @brief 构造函数
     * @param hold_down_seconds hold-down 时长，默认 30 天
     * @param initial_anchors 初始 DS/DNSKEY 信任锚
     */
    explicit dns_trust_anchor_store(seconds hold_down_seconds = seconds{30U * 24U * 60U * 60U},
                                    vector<dns_record> initial_anchors = {});

    dns_trust_anchor_store(const dns_trust_anchor_store&) = delete;
    dns_trust_anchor_store& operator=(const dns_trust_anchor_store&) = delete;

    /**
     * @brief 观察一次 DNSKEY RRset
     * @param dnskey_rrset 根区 DNSKEY RRset
     * @param now 当前 Unix 时间戳
     * @return 当前有效锚
     */
    vector<dns_record> observe(const vector<dns_record>& dnskey_rrset, uint32_t now);

    /**
     * @brief 获取当前有效锚
     * @return DS/DNSKEY 记录列表
     */
    NEFORCE_NODISCARD vector<dns_record> anchors() const;

    /**
     * @brief 查询指定密钥的状态
     * @param key_tag 密钥标签
     * @param algorithm 算法
     * @return 锚状态，未知密钥返回 removed
     */
    NEFORCE_NODISCARD anchor_state state_for(uint16_t key_tag, uint8_t algorithm) const;
};


/**
 * @brief DNSSEC 辅助查询回调
 *
 * 用于获取指定名称与类型的 RRset。回调应返回原始应答验证器，自身负责筛选与校验。
 */
using dnssec_fetch = function<dns_query_result(string_view, dns_record::raw)>;


/**
 * @class dnssec_validator
 * @brief DNSSEC 验证器
 *
 * 验证器使用可注入的查询回调获取 DNSKEY/DS 记录，并以配置的信任锚为起点，自顶向下验证 DNSKEY 链，
 * 再用链上密钥校验应答中的 RRSIG；NXDOMAIN/NODATA 使用 NSEC/NSEC3 认证拒绝证明。
 */
class NEFORCE_API dnssec_validator {
public:
    /**
     * @brief 构造函数
     * @param fetch DNSKEY/DS 查询回调
     * @param trust_anchors 信任锚 DS 记录，为空时使用内置根区信任锚
     */
    explicit dnssec_validator(dnssec_fetch fetch, vector<dns_record> trust_anchors = {});

    /**
     * @brief 验证一次 DNS 应答
     * @param result 待验证应答
     * @param qname 查询名称
     * @param qtype 查询类型
     * @return 验证结论
     */
    NEFORCE_NODISCARD dnssec_validation validate(const dns_query_result& result, string_view qname,
                                                 dns_record::raw qtype) const;

    /**
     * @brief 解析 DNSKEY 记录
     * @param record DNSKEY 资源记录
     * @return 解析结果，格式无效时返回空
     */
    NEFORCE_NODISCARD static optional<dnssec_dnskey> parse_dnskey(const dns_record& record);

    /**
     * @brief 解析 DS 记录
     * @param record DS 资源记录
     * @return 解析结果，格式无效时返回空
     */
    NEFORCE_NODISCARD static optional<dnssec_ds> parse_ds(const dns_record& record);

    /**
     * @brief 解析 RRSIG 记录
     * @param record RRSIG 资源记录
     * @return 解析结果，格式无效时返回空
     */
    NEFORCE_NODISCARD static optional<dnssec_rrsig> parse_rrsig(const dns_record& record);

    /**
     * @brief 计算 DNSKEY 的密钥标签
     * @param dnskey DNSKEY 资源记录
     * @return 密钥标签，格式无效时返回 0
     */
    NEFORCE_NODISCARD static uint16_t key_tag(const dns_record& dnskey);

    /**
     * @brief 用 DNSKEY 校验 DS 摘要
     * @param ds DS 资源记录
     * @param dnskey DNSKEY 资源记录
     * @return 摘要匹配且标签/算法一致时返回 true
     */
    NEFORCE_NODISCARD static bool verify_ds(const dns_record& ds, const dns_record& dnskey);

    /**
     * @brief 用 DNSKEY 校验 RRset 的 RRSIG
     * @param rrset 同一 name/type/class 的资源记录集合
     * @param rrsig 覆盖该 RRset 的 RRSIG 记录
     * @param dnskey 签名密钥记录
     * @param now 校验时刻，0 表示系统当前时间
     * @param error 可选失败原因输出
     * @return 签名有效返回 true
     */
    NEFORCE_NODISCARD static bool verify_rrsig(const vector<dns_record>& rrset, const dns_record& rrsig,
                                               const dns_record& dnskey, uint32_t now = 0, string* error = nullptr);

    /**
     * @brief 查询算法是否受支持
     * @param algorithm IANA DNSSEC 算法号
     * @return 支持返回 true
     */
    NEFORCE_NODISCARD static bool is_supported_algorithm(uint8_t algorithm) noexcept;

    /**
     * @brief 获取内置根区信任锚
     * @return DS 资源记录列表
     */
    NEFORCE_NODISCARD static vector<dns_record> default_trust_anchors();

private:
    struct impl;
    shared_ptr<impl> impl_;
};

/** @} */ // DNS

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_DNS_DNSSEC_HPP__
