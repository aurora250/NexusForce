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
 * - **RFC 8463**：Ed25519-SHA256 DKIM 签名算法
 *   https://www.rfc-editor.org/rfc/rfc8463.html
 * - **RFC 7489**：Domain-based Message Authentication, Reporting, and Conformance (DMARC)
 *   https://www.rfc-editor.org/rfc/rfc7489.html
 */

#include "NeForce/network/dns/dns_resolver.hpp"
#include "NeForce/network/smtp/smtp_session.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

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
 * @struct spf_options
 * @brief SPF 检查选项
 */
struct NEFORCE_API spf_options {
    int max_dns_lookups{10};     ///< 导致 DNS 查询的 term 上限
    int max_void_lookups{2};     ///< void lookup 数量上限
    int max_recursion_depth{10}; ///< include/redirect 递归深度上限
    bool enable_ptr{true};       ///< 是否启用 ptr 机制与 %{p} 宏
    bool enable_exp{true};       ///< 是否查询并展开 exp= 说明文本
};


/**
 * @brief SPF 记录查询回调
 * @param name 查询域名
 * @param type 记录类型
 * @return 返回值按记录类型解释：
 *          - TXT：所有 TXT 记录以 '\\n' 分隔
 *          - A/AAAA：所有地址以 '\\n' 分隔
 *          - MX：所有 "优先级 主机名" 记录以 '\\n' 分隔
 *          - PTR：所有主机名以 '\\n' 分隔
 */
using spf_record_provider = function<optional<string>(string_view name, dns::dns_record::raw type)>;


/**
 * @class spf_checker
 * @brief SPF 检查器
 *
 * 实现 RFC 7208 检查语义，包括 SPF 宏展开（%{s}、%{l}、%{o}、%{d}、%{i}、%{p}、%{h}、%{v} 与 %%/%_/%- 转义）、
 * include/redirect 递归、a/mx/ptr/exists 机制、void lookup 限制与 exp= 说明文本。
 *
 * @note ptr 机制与 %{p} 宏在 RFC 7208 §5.5 中已不推荐发布，可通过 spf_options::enable_ptr 显式禁用
 */
class NEFORCE_API spf_checker {
private:
    struct eval_state;

    dns::dns_resolver* resolver_{nullptr}; ///< DNS 解析器
    spf_record_provider provider_;         ///< 记录查询回调
    spf_options options_;                  ///< 检查选项

    NEFORCE_NODISCARD optional<string> lookup(string_view name, dns::dns_record::raw type) const;
    spf_result evaluate(const string& domain, eval_state& state) const;
    vector<string> collect_validated_domains(eval_state& state, bool count_lookup) const;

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
     * @brief 构造使用 DNS 解析器与自定义选项的检查器
     * @param resolver DNS 解析器
     * @param options 检查选项
     */
    spf_checker(dns::dns_resolver& resolver, spf_options options);

    /**
     * @brief 构造使用自定义记录回调与自定义选项的检查器
     * @param resolver DNS 解析器
     * @param provider 记录查询回调
     * @param options 检查选项
     */
    spf_checker(dns::dns_resolver& resolver, spf_record_provider provider, spf_options options);

    /**
     * @brief 执行 SPF 检查
     * @param client_ip SMTP 客户端 IP 地址
     * @param helo SMTP HELO/EHLO 域名
     * @param mail_from MAIL FROM 地址；空或 "<>" 表示空反向路径
     * @return SPF 检查结果
     * @note 记录回调或 DNS 查询抛出的异常会被转换为 temperror
     */
    NEFORCE_NODISCARD spf_result check(string_view client_ip, string_view helo, string_view mail_from) const;

    /**
     * @brief 获取当前检查选项
     * @return 选项常量引用
     */
    NEFORCE_NODISCARD const spf_options& options() const noexcept;

    /**
     * @brief 替换检查选项
     * @param options 新选项
     */
    void set_options(spf_options options) noexcept;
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
 * @return 该名称的 TXT 记录，多条记录以 '\\n' 分隔
 */
using dkim_key_provider = function<optional<string>(string_view)>;


/**
 * @class dkim_verifier
 * @brief DKIM 验证器
 *
 * 解析邮件中的全部 DKIM-Signature 头，
 * 支持 rsa-sha256/rsa-sha1/ed25519-sha256、simple/relaxed 头规范化与 simple/relaxed 正文规范化。
 *
 * @note Ed25519 公钥的 p= 可以是 32 字节原始密钥，也可以是 DER SubjectPublicKeyInfo
 * @note rsa-sha1 仅用于验证历史邮件，产生新签名时应使用 rsa-sha256
 */
class NEFORCE_API dkim_verifier final {
private:
    dns::dns_resolver* resolver_{nullptr}; ///< DNS 解析器
    dkim_key_provider provider_;           ///< 公钥记录查询回调

    NEFORCE_NODISCARD optional<string> lookup_key(string_view name) const;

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
    NEFORCE_NODISCARD dkim_result verify(string_view raw_message) const;
};


/**
 * @brief 验证邮件的 DKIM 签名
 * @param raw_message 原始邮件
 * @param resolver DNS 解析器
 * @return DKIM 验证结果
 */
NEFORCE_API dkim_result verify_dkim(string_view raw_message, dns::dns_resolver& resolver);


/**
 * @enum dkim_canonicalization
 * @brief DKIM 规范化算法
 */
enum class dkim_canonicalization : uint8_t {
    simple, ///< 不做任何修改
    relaxed ///< 折叠空白、折叠头与正文末尾空行
};

/**
 * @struct dkim_signing_options
 * @brief DKIM 签名选项
 */
struct NEFORCE_API dkim_signing_options {
    string domain;   ///< d= 签名域
    string selector; ///< s= 选择器
    string identity; ///< i= 身份标识，可空

    dkim_canonicalization header_canonicalization{dkim_canonicalization::relaxed}; ///< 头规范化算法
    dkim_canonicalization body_canonicalization{dkim_canonicalization::relaxed};   ///< 正文规范化算法

    vector<string> signed_headers;  ///< h= 头字段列表；为空时使用 From/To/Subject/Date/Message-ID
    bool include_timestamp{true};   ///< 是否加入 t= 签名时间
    optional<uint64_t> timestamp;   ///< 指定 t= 值；为空时使用当前时间
    optional<uint64_t> expiration;  ///< 指定 x= 过期时间；为空时不加 x=
    optional<uint64_t> body_length; ///< 指定 l= 正文长度；为空时签名整个正文
};

/**
 * @class dkim_signer
 * @brief DKIM 签名器
 *
 * 从 PEM 私钥加载 RSA 或 Ed25519 密钥，生成 rsa-sha256 或 ed25519-sha256 的 DKIM-Signature。
 */
class NEFORCE_API dkim_signer final {
public:
    /**
     * @brief 从 PEM 私钥构造签名器
     * @param private_key_pem PEM 编码的 RSA 或 Ed25519 私钥
     * @throws value_exception 私钥为空、无法解析或算法不支持时抛出
     */
    explicit dkim_signer(string_view private_key_pem);

    ~dkim_signer();

    dkim_signer(dkim_signer&& other) noexcept;
    dkim_signer& operator=(dkim_signer&& other) noexcept;

    dkim_signer(const dkim_signer&) = delete;
    dkim_signer& operator=(const dkim_signer&) = delete;

    /**
     * @brief 判断签名器是否持有可用私钥
     * @return 持有可用私钥返回 true
     */
    NEFORCE_NODISCARD bool valid() const noexcept;

    /**
     * @brief 获取签名算法名
     * @return "rsa-sha256" 或 "ed25519-sha256"
     */
    NEFORCE_NODISCARD string algorithm() const;

    /**
     * @brief 为邮件生成 DKIM-Signature 头
     * @param raw_message 原始邮件
     * @param options 签名选项
     * @return 不含 CRLF 的完整 "DKIM-Signature: ..." 头
     * @throws value_exception d=/s= 缺失、h= 不含 From、正文长度 l= 非法或签名失败时抛出
     */
    NEFORCE_NODISCARD string sign_header(string_view raw_message, const dkim_signing_options& options) const;

    /**
     * @brief 为邮件签名并返回带签名邮件
     * @param raw_message 原始邮件
     * @param options 签名选项
     * @return 在邮件头部插入 DKIM-Signature 后的完整邮件
     * @throws value_exception d=/s= 缺失、h= 不含 From、正文长度 l= 非法或签名失败时抛出
     */
    NEFORCE_NODISCARD string sign(string_view raw_message, const dkim_signing_options& options) const;

private:
    struct impl;
    unique_ptr<impl> impl_;
};

/**
 * @brief 使用 PEM 私钥为邮件签名
 * @param raw_message 原始邮件
 * @param private_key_pem PEM 编码的 RSA 或 Ed25519 私钥
 * @param options 签名选项
 * @return 在邮件头部插入 DKIM-Signature 后的完整邮件
 * @throws value_exception 私钥不可用或签名参数非法时抛出
 */
NEFORCE_API string sign_dkim(string_view raw_message, string_view private_key_pem, const dkim_signing_options& options);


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
 * @struct dmarc_fo_options
 * @brief DMARC fo= 失败报告选项
 */
struct NEFORCE_API dmarc_fo_options {
    bool on_all_fail{true};   ///< "0"，SPF 与 DKIM 均失败时报告
    bool on_any_fail{false};  ///< "1"，任一认证失败时报告
    bool on_dkim_fail{false}; ///< "d"，DKIM 失败时报告
    bool on_spf_fail{false};  ///< "s"，SPF 失败时报告
};

/**
 * @struct dmarc_options
 * @brief DMARC 评估选项
 */
struct NEFORCE_API dmarc_options {
    /**
     * @brief 公共后缀列表查询回调
     * @param domain 待查询的域名
     * @return 该域名的公共后缀，返回空 optional 表示回退到内置常见后缀表，支持多级后缀
     */
    using public_suffix_provider = function<optional<string>(string_view domain)>;

    public_suffix_provider public_suffix; ///< 可注入的 PSL 查询，为空时使用内置常见多级后缀表
    function<uint32_t()> pct_sampler;     ///< pct= 抽样回调，应返回 [0,100)，为空时使用基于域名的确定性抽样
};

/**
 * @struct dmarc_result
 * @brief DMARC 评估结果
 */
struct NEFORCE_API dmarc_result {
    dmarc_policy policy{dmarc_policy::none};           ///< 抽样后实际生效的策略
    dmarc_policy published_policy{dmarc_policy::none}; ///< 记录中 p=/sp= 原始策略

    bool aligned{false};      ///< SPF 或 DKIM 是否对齐
    bool spf_aligned{false};  ///< SPF 是否对齐
    bool dkim_aligned{false}; ///< DKIM 是否对齐
    bool pct_sampled{true};   ///< 是否落入 pct= 抽样的生效范围
    uint8_t pct{100};         ///< pct= 百分比，缺省为 100

    dmarc_alignment_mode dkim_alignment{dmarc_alignment_mode::relaxed}; ///< adkim= 对齐模式
    dmarc_alignment_mode spf_alignment{dmarc_alignment_mode::relaxed};  ///< aspf= 对齐模式

    dmarc_fo_options fo;          ///< fo= 失败报告选项
    vector<string> rf{"afrf"};    ///< rf= 报告格式列表，缺省为 "afrf"
    seconds ri{86400};            ///< ri= 聚合报告间隔
    vector<string> rua;           ///< rua= 聚合报告接收地址
    vector<string> ruf;           ///< ruf= 失败报告接收地址
    string from_domain;           ///< RFC 5322 From 头中的域
    string organizational_domain; ///< From 域的组织域
    string domain;                ///< 发布 DMARC 记录的域
    string reason;                ///< 人类可读的说明
};

/**
 * @struct dmarc_report_dkim_auth
 * @brief DMARC 聚合报告中的 DKIM 认证结果
 */
struct NEFORCE_API dmarc_report_dkim_auth {
    string domain;   ///< 签名的 d= 域
    string selector; ///< 签名的 s= 选择器
    string result;   ///< "pass" 或 "fail"
};

/**
 * @struct dmarc_report_spf_auth
 * @brief DMARC 聚合报告中的 SPF 认证结果
 */
struct NEFORCE_API dmarc_report_spf_auth {
    string domain; ///< SPF 检查使用的域
    string result; ///< SPF 结果文本，如 "pass"/"fail"/"softfail"
};

/**
 * @struct dmarc_report_record
 * @brief DMARC 聚合报告中的单条消息聚合记录
 */
struct NEFORCE_API dmarc_report_record {
    string source_ip;                             ///< 投递该邮件的客户端 IP
    uint32_t count{1};                            ///< 聚合消息数量
    dmarc_policy disposition{dmarc_policy::none}; ///< 该组消息的处置
    string dkim_result{"fail"};                   ///< DMARC 视角的 DKIM 结果，"pass"/"fail"
    string spf_result{"fail"};                    ///< DMARC 视角的 SPF 结果，"pass"/"fail"
    string header_from;                           ///< RFC 5322 From 域
    vector<dmarc_report_dkim_auth> dkim_auth;     ///< 各 DKIM 签名的认证结果
    vector<dmarc_report_spf_auth> spf_auth;       ///< SPF 的认证结果
};

/**
 * @struct dmarc_aggregate_report
 * @brief DMARC 聚合反馈报告
 */
struct NEFORCE_API dmarc_aggregate_report {
    string org_name;           ///< 报告组织名称
    string email;              ///< 报告联系人邮箱
    string extra_contact_info; ///< 可选附加联系信息
    string report_id;          ///< 报告唯一标识
    uint64_t date_begin{0};    ///< 报告覆盖区间开始
    uint64_t date_end{0};      ///< 报告覆盖区间结束
    string domain;             ///< 被评估的策略域

    dmarc_policy policy{dmarc_policy::none};           ///< 生效的 p=
    dmarc_policy subdomain_policy{dmarc_policy::none}; ///< 生效的 sp=

    dmarc_alignment_mode adkim{dmarc_alignment_mode::relaxed}; ///< adkim=
    dmarc_alignment_mode aspf{dmarc_alignment_mode::relaxed};  ///< aspf=

    uint8_t pct{100};                    ///< pct=
    string fo{"0"};                      ///< fo= 文本
    vector<dmarc_report_record> records; ///< 聚合记录
};

/**
 * @brief 构造 DMARC 聚合报告 XML
 * @param report 报告内容
 * @return UTF-8 编码的 XML 文本
 */
NEFORCE_API string build_dmarc_aggregate_report_xml(const dmarc_aggregate_report& report);


/**
 * @class dmarc_evaluator
 * @brief DMARC 评估器
 *
 * 查询 "_dmarc.<from>" 的 v=DMARC1 记录，
 * 先查询精确域，再回退到公共后缀列表计算出的组织域，
 * 解析 p=、sp=、adkim=、aspf=、pct=、fo=、rf=、ri=、rua=、ruf=，并依据 SPF/DKIM 结果判断对齐。
 *
 * @note 组织域默认使用内置常见多级后缀表，可通过 dmarc_options::public_suffix 注入完整 PSL
 * @note pct= 抽样由 dmarc_options::pct_sampler 提供，未注入时使用基于域名的确定性抽样
 */
class NEFORCE_API dmarc_evaluator final {
public:
    /**
     * @brief DMARC 记录查询回调
     * @param domain "_dmarc.<domain>"，返回该名称的 TXT 记录，换行符分隔
     * @return 记录查询，返回空 optional 表示不存在
     */
    using record_provider = function<optional<string>(string_view domain)>;

private:
    dns::dns_resolver* resolver_{nullptr}; ///< DNS 解析器
    record_provider provider_;             ///< DMARC 记录查询回调
    dmarc_options options_;                ///< 评估选项

    NEFORCE_NODISCARD optional<string> lookup(string_view name) const;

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
    dmarc_evaluator(dns::dns_resolver& resolver, record_provider provider);

    /**
     * @brief 构造使用 DNS 解析器与自定义选项的评估器
     * @param resolver DNS 解析器
     * @param options 评估选项
     */
    dmarc_evaluator(dns::dns_resolver& resolver, dmarc_options options);

    /**
     * @brief 构造使用自定义记录回调与自定义选项的评估器
     * @param resolver DNS 解析器
     * @param provider DMARC 记录查询回调
     * @param options 评估选项
     */
    dmarc_evaluator(dns::dns_resolver& resolver, record_provider provider, dmarc_options options);

    /**
     * @brief 评估 DMARC 策略与对齐
     * @param from RFC 5322 From 头中的域名
     * @param spf SPF 检查结果
     * @param dkim DKIM 验证结果
     * @return DMARC 评估结果
     */
    NEFORCE_NODISCARD dmarc_result evaluate(string_view from, const spf_result& spf, const dkim_result& dkim) const;

    /**
     * @brief 获取当前评估选项
     * @return 选项常量引用
     */
    NEFORCE_NODISCARD const dmarc_options& options() const noexcept;

    /**
     * @brief 替换评估选项
     * @param options 新选项
     */
    void set_options(dmarc_options options) noexcept;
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

        vector<string> blocked_domains;   ///< 黑名单域名
        vector<string> blocked_addresses; ///< 黑名单完整地址
        vector<string> keywords;          ///< 可疑关键词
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
    NEFORCE_NODISCARD const config& configuration() const noexcept;

    /**
     * @brief 替换配置
     * @param cfg 新配置
     */
    void set_config(config cfg) noexcept;
};

/** @} */ // SMTP

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_SECURITY_HPP__
