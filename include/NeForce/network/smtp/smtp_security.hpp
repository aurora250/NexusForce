#ifndef NEFORCE_NETWORK_SMTP_SMTP_SECURITY_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_SECURITY_HPP__

/**
 * @file smtp_security.hpp
 * @brief SMTP 安全组件：SPF、DKIM、DMARC 与反垃圾过滤
 *
 * 在 SMTP 会话/邮件投递链路上提供发件人身份认证与基础反垃圾能力。
 *
 * @section smtp_security_standards 对齐的国际标准
 * - **RFC 7208**：Sender Policy Framework (SPF)
 *   https://www.rfc-editor.org/rfc/rfc7208.html
 * - **RFC 6376**：DomainKeys Identified Mail (DKIM) Signatures
 *   https://www.rfc-editor.org/rfc/rfc6376.html
 * - **RFC 7489**：Domain-based Message Authentication, Reporting, and Conformance (DMARC)
 *   https://www.rfc-editor.org/rfc/rfc7489.html
 */

#include "NeForce/network/dns/dns_resolver.hpp"
#include "NeForce/network/smtp/smtp_session.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

/**
 * @enum spf_status
 * @brief SPF 检查结果状态
 */
enum class spf_status : uint8_t {
    none,      ///< 未找到 SPF 记录或无法提取域名
    neutral,   ///< 发布者未明确声明是否授权
    pass,      ///< 客户端地址被授权
    fail,      ///< 客户端地址未被授权
    softfail,  ///< 客户端地址很可能未被授权
    temperror, ///< 临时性 DNS 错误
    permerror  ///< 记录语法错误或处理限制被触发
};

/**
 * @struct spf_result
 * @brief SPF 检查结果
 */
struct NEFORCE_API spf_result {
    spf_status status{spf_status::none}; ///< 检查状态
    string domain;                       ///< 被检查的发件人域
    string explanation;                  ///< 人类可读的说明
};

/**
 * @brief SPF 记录查询回调
 * @param name 查询域名
 * @param type 记录类型
 * @return 返回值按记录类型解释：
 *          - TXT：所有 TXT 记录以 '\n' 分隔
 *          - A/AAAA：所有地址以 '\n' 分隔
 *          - MX：所有 "优先级 主机名" 记录以 '\n' 分隔
 */
using spf_record_provider = function<optional<string>(string_view name, dns::dns_record::raw type)>;


/**
 * @class spf_checker
 * @brief SPF 检查器
 * @note 本实现不展开 SPF 宏 %{...}，包含宏的域名规格会产生 permerror
 */
class NEFORCE_API spf_checker {
private:
    struct eval_state;

    dns::dns_resolver* resolver_{nullptr}; ///< DNS 解析器
    spf_record_provider provider_;         ///< 记录查询回调

    NEFORCE_NODISCARD optional<string> lookup(string_view name, dns::dns_record::raw type) const;
    spf_result evaluate(const string& domain, eval_state& state) const;

public:
    /**
     * @brief 构造使用 DNS 解析器的检查器
     * @param resolver DNS 解析器
     */
    explicit spf_checker(dns::dns_resolver& resolver);

    /**
     * @brief 构造使用自定义记录回调的检查器
     * @param resolver DNS 解析器
     * @param provider 记录查询回调
     */
    spf_checker(dns::dns_resolver& resolver, spf_record_provider provider);

    /**
     * @brief 执行 SPF 检查
     * @param client_ip SMTP 客户端 IP 地址
     * @param helo SMTP HELO/EHLO 域名
     * @param mail_from MAIL FROM 地址；空或 "<>" 表示空反向路径
     * @return SPF 检查结果
     * @note 记录回调或 DNS 查询抛出的异常会被转换为 temperror
     */
    NEFORCE_NODISCARD spf_result check(string_view client_ip, string_view helo, string_view mail_from) const;
};

/**
 * @enum dkim_status
 * @brief DKIM 验证结果状态
 */
enum class dkim_status : uint8_t {
    none,      ///< 邮件中没有 DKIM-Signature
    pass,      ///< 至少一个签名验证通过
    fail,      ///< 签名验证失败
    temperror, ///< 临时性 DNS 错误
    permerror  ///< 签名或密钥记录语法错误、不支持的算法
};

/**
 * @struct dkim_result
 * @brief DKIM 验证结果
 */
struct NEFORCE_API dkim_result {
    dkim_status status{dkim_status::none}; ///< 验证状态
    string domain;                         ///< d= 签名域
    string selector;                       ///< s= 选择器
    string reason;                         ///< 失败/错误的说明
};

/**
 * @brief DKIM 公钥记录查询回调
 * @param name "<selector>._domainkey.<domain>" 公钥
 * @return 该名称的 TXT 记录，多条记录以 '\n' 分隔
 */
using dkim_key_provider = function<optional<string>(string_view)>;


/**
 * @class dkim_verifier
 * @brief DKIM 验证器
 *
 * 解析邮件中的全部 DKIM-Signature 头，
 * 支持 rsa-sha256/rsa-sha1、simple/relaxed 头规范化与 simple/relaxed 正文规范化。
 *
 * @note 仅支持 RSA 公钥，不支持 Ed25519
 */
class NEFORCE_API dkim_verifier final {
private:
    dns::dns_resolver* resolver_{nullptr}; ///< DNS 解析器
    dkim_key_provider provider_;           ///< 公钥记录查询回调

    optional<string> lookup_key(string_view name) const;

public:
    /**
     * @brief 构造使用 DNS 解析器的验证器
     * @param resolver DNS 解析器
     */
    explicit dkim_verifier(dns::dns_resolver& resolver);

    /**
     * @brief 构造使用自定义公钥记录回调的验证器
     * @param resolver DNS 解析器
     * @param provider 公钥记录查询回调
     */
    dkim_verifier(dns::dns_resolver& resolver, dkim_key_provider provider);

    /**
     * @brief 验证邮件中的 DKIM 签名
     * @param raw_message 原始邮件
     * @return DKIM 验证结果
     * @note 公钥记录或 DNS 查询抛出的异常会被转换为 temperror
     */
    dkim_result verify(string_view raw_message) const;
};


/**
 * @brief 验证邮件的 DKIM 签名
 * @param raw_message 原始邮件
 * @param resolver DNS 解析器
 * @return DKIM 验证结果
 */
NEFORCE_API dkim_result verify_dkim(string_view raw_message, dns::dns_resolver& resolver);


/**
 * @enum dmarc_policy
 * @brief DMARC 处置策略
 */
enum class dmarc_policy : uint8_t {
    none,       ///< 仅监控
    quarantine, ///< 隔离
    reject      ///< 拒绝
};

/**
 * @enum dmarc_alignment_mode
 * @brief DMARC 对齐模式
 */
enum class dmarc_alignment_mode : uint8_t {
    relaxed, ///< 组织域对齐
    strict   ///< 精确域名对齐
};

/**
 * @struct dmarc_result
 * @brief DMARC 评估结果
 */
struct NEFORCE_API dmarc_result {
    dmarc_policy policy{dmarc_policy::none}; ///< 适用于该邮件的策略
    bool aligned{false};                     ///< SPF 或 DKIM 是否对齐
    bool spf_aligned{false};                 ///< SPF 是否对齐
    bool dkim_aligned{false};                ///< DKIM 是否对齐
    string domain;                           ///< 发布 DMARC 记录的域
    string reason;                           ///< 人类可读的说明
};


/**
 * @brief DMARC 记录查询回调
 *
 * 参数为 "_dmarc.<domain>"，返回该名称的 TXT 记录，多条以 '\n' 分隔。
 * 返回空 optional 表示记录不存在。
 */
using dmarc_record_provider = function<optional<string>(string_view)>;


/**
 * @class dmarc_evaluator
 * @brief DMARC（RFC 7489）评估器
 *
 * 查询 "_dmarc.<from>" 的 v=DMARC1 记录，解析 p=、sp=、adkim=、aspf=，
 * 并依据 SPF/DKIM 结果判断对齐。rua/ruf 仅忽略。
 *
 * @note 组织域通过标签回溯（取最后两级）近似，未使用公共后缀列表（PSL）；
 *       对 co.uk 等公共后缀下的域名可能产生错误的 relaxed 对齐判断。
 * @note 未实现 DMARC 报告（rua/ruf）发送与 pct= 抽样。
 */
class NEFORCE_API dmarc_evaluator final {
private:
    dns::dns_resolver* resolver_{nullptr}; ///< DNS 解析器
    dmarc_record_provider provider_;       ///< DMARC 记录查询回调

    optional<string> lookup(string_view name) const;

public:
    /**
     * @brief 构造使用 DNS 解析器的评估器
     * @param resolver DNS 解析器
     */
    explicit dmarc_evaluator(dns::dns_resolver& resolver);

    /**
     * @brief 构造使用自定义记录回调的评估器
     * @param resolver DNS 解析器
     * @param provider DMARC 记录查询回调
     */
    dmarc_evaluator(dns::dns_resolver& resolver, dmarc_record_provider provider);

    /**
     * @brief 评估 DMARC 策略与对齐
     * @param from_domain RFC 5322 From 头中的域名
     * @param spf SPF 检查结果
     * @param dkim DKIM 验证结果
     * @return DMARC 评估结果
     */
    dmarc_result evaluate(string_view from_domain, const spf_result& spf, const dkim_result& dkim) const;
};


/**
 * @class spam_filter
 * @brief 基于规则的可配置反垃圾过滤器
 *
 * 评分项：
 * - 超出收件人上限
 * - 缺失 Date/Message-ID
 * - 全大写主题
 * - 危险附件扩展名
 * - 主题/正文关键词
 * - 发件人或收件人黑名单
 */
class NEFORCE_API spam_filter {
public:
    /**
     * @struct config
     * @brief 反垃圾过滤配置
     */
    struct config {
        size_t max_recipients{20};         ///< 收件人数量上限，超出加分
        int excess_recipients_score{3};    ///< 超出收件人上限的加分
        int missing_date_score{2};         ///< 缺失 Date 头的加分
        int missing_message_id_score{2};   ///< 缺失 Message-ID 头的加分
        int uppercase_subject_score{2};    ///< 全大写主题的加分
        int dangerous_attachment_score{3}; ///< 危险附件扩展名的加分
        int keyword_score{1};              ///< 每个命中关键词的加分
        int blocked_score{10};             ///< 黑名单命中的加分
        int spam_threshold{5};             ///< 判定为垃圾邮件的分数阈值

        vector<string> dangerous_extensions{".exe", ".scr", ".bat", ".cmd", ".pif",
                                            ".js",  ".vbs", ".jar", ".msi", ".ps1"}; ///< 危险附件扩展名

        vector<string> blocked_domains;                                              ///< 黑名单域名
        vector<string> blocked_addresses;                                            ///< 黑名单完整地址
        vector<string> keywords;                                                     ///< 可疑关键词
    };

private:
    config config_; ///< 当前配置

public:
    spam_filter();

    /**
     * @brief 使用指定配置构造
     * @param cfg 过滤配置
     */
    explicit spam_filter(config cfg);

    /**
     * @brief 计算邮件事务的垃圾评分
     * @param transaction SMTP 事务
     * @return 垃圾评分
     */
    NEFORCE_NODISCARD int score(const smtp_transaction& transaction) const;

    /**
     * @brief 判断邮件事务是否为垃圾邮件
     * @param transaction SMTP 事务
     * @return 命中黑名单或评分达到阈值返回 true
     */
    NEFORCE_NODISCARD bool is_spam(const smtp_transaction& transaction) const;

    /**
     * @brief 获取当前配置
     * @return 配置常量引用
     */
    NEFORCE_NODISCARD const config& configuration() const noexcept { return config_; }

    /**
     * @brief 替换配置
     * @param cfg 新配置
     */
    void set_config(config cfg) noexcept { config_ = move(cfg); }
};

/** @} */ // SMTP

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_SECURITY_HPP__
