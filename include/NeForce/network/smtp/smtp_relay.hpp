#ifndef NEFORCE_NETWORK_SMTP_SMTP_RELAY_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_RELAY_HPP__

/**
 * @file smtp_relay.hpp
 * @brief SMTP 多级中继
 *
 * 邮件投递与中继，可直接投递到配置的 smarthost，也可按收件人域查询 MX 并逐个主机尝试。
 */

#include "NeForce/network/smtp/smtp_queue.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

class mta_sts_resolver;


/**
 * @class smtp_relay
 * @brief SMTP 多级中继
 *
 * 投递策略：
 * - 配置 `smarthost` 时，所有邮件直接提交给 smarthost
 * - 未配置时，按收件人域查询 MX，按优先级从低到高尝试，同优先级主机轮转
 * - 队列条目带有 `next_hop` 时优先投递到该下一跳，失败后可回退到 smarthost
 *
 * @note smarthost 为 IP 字面量时不进行 SNI 与证书主机名校验；建议使用域名并配置可用的 DNS 解析器
 * @warning 仅含 `Cc`/`Bcc` 收件人的域会将该域收件人提升为信封 `To`
 */
class NEFORCE_API smtp_relay final {
public:
    /**
     * @struct config
     * @brief SMTP 中继配置
     */
    struct config {
        string hostname{"localhost"};        ///< 本地主机名，用于 EHLO
        string smarthost;                    ///< 可选 smarthost，空表示按 MX 直接投递
        ports port{ports::smtp};             ///< SMTP 服务器端口
        tls_mode mode{tls_mode::none};       ///< TLS 模式
        milliseconds timeout{30000};         ///< SMTP 命令与数据阶段超时
        smtp_queue* queue{nullptr};          ///< 可选投递队列，空表示失败后不保留
        dns::dns_resolver* dns{nullptr};     ///< 可选 DNS 解析器，MX 路由必需
        mta_sts_resolver* mta_sts{nullptr};  ///< 可选 MTA-STS 策略解析器
        bool require_mta_sts{false};         ///< 是否要求成功取得 MTA-STS 策略
        uint32_t max_hops{5};                ///< 最大中继跳数，0 无效
        string username;                     ///< smarthost AUTH 用户名
        string password;                     ///< smarthost AUTH 密码
        auth_method auth{auth_method::none}; ///< smarthost AUTH 方式
        ssl_context* tls_context{nullptr};   ///< 外部 TLS 上下文，非空时优先于内置上下文
        path ca_file;                        ///< 内置 TLS 上下文的 CA 证书文件
        path ca_path;                        ///< 内置 TLS 上下文的 CA 目录
        bool verify_peer{true};              ///< 是否校验 smarthost 证书
        size_t max_per_domain{0};            ///< 每收件人域同时投递上限，0 表示不限
        milliseconds retry_lease{60000};     ///< retry_due 投递期间持有的队列租约时长
    };

    /**
     * @enum delivery_status
     * @brief 投递结果状态
     */
    enum class delivery_status {
        success,  ///< 全部收件人投递成功
        partial,  ///< 部分收件人投递成功
        tempfail, ///< 临时失败，可稍后重试
        permfail  ///< 永久失败，重试通常无效
    };

    /**
     * @struct delivery_result
     * @brief 单次投递的详细结果
     */
    struct delivery_result {
        delivery_status status{delivery_status::success}; ///< 投递状态
        vector<string> failed_recipients;                 ///< 投递失败的收件人
        string error;                                     ///< 诊断信息

        /**
         * @brief 是否全部投递成功
         * @return 状态为 `success` 时返回 true
         */
        NEFORCE_NODISCARD bool succeeded() const noexcept { return status == delivery_status::success; }
    };

private:
    config config_{};                     ///< 中继配置
    unique_ptr<ssl_context> ssl_context_; ///< 客户端证书上下文
    mutable mutex rotation_mutex_;        ///< 保护 MX 轮转计数
    map<string, uint32_t> rotations_;     ///< 每个收件人域的 MX 轮转计数
    mutable mutex domain_mutex_;          ///< 保护按域并发计数
    map<string, size_t> active_domains_;  ///< 每个收件人域当前投递中的数量

    class domain_guard;

    NEFORCE_NODISCARD bool send_to_host(const smtp_message& message, const string& host, bool authenticate,
                                        string& error);
    NEFORCE_NODISCARD bool send_relay(const smtp_message& message, const string& host, uint32_t hops, string& error);
    NEFORCE_NODISCARD bool deliver_mx(const smtp_message& message, string& error,
                                      optional<smtp_message>& failed_message);
    NEFORCE_NODISCARD bool route_message(const smtp_message& message, const string& next_hop, string& error,
                                         optional<smtp_message>& failed_message);
    void enqueue_failure(const smtp_message& message, const string& next_hop, const string& error);
    void enqueue_bounce_and_remove(const smtp_queue::entry& stored, const string& error);
    NEFORCE_NODISCARD size_t next_rotation(const string& domain, size_t count);
    NEFORCE_NODISCARD bool acquire_domain(const string& domain);
    void release_domain(const string& domain) noexcept;
    NEFORCE_NODISCARD size_t retry_due_impl(size_t limit, bool bounce_on_exhaustion);

public:
    smtp_relay();

    /**
     * @brief 构造函数
     * @param cfg 中继配置
     * @throws value_exception hostname 为空、max_hops 为 0 或端口无效时抛出
     * @throws ssl_exception 启用 TLS 但 SSL 上下文创建失败时抛出
     */
    explicit smtp_relay(config cfg);

    smtp_relay(const smtp_relay&) = delete;
    smtp_relay& operator=(const smtp_relay&) = delete;
    smtp_relay(smtp_relay&&) = delete;
    smtp_relay& operator=(smtp_relay&&) = delete;

    /**
     * @brief 设置中继配置
     * @param cfg 新配置
     * @throws value_exception 配置无效时抛出
     * @throws ssl_exception 启用 TLS 但 SSL 上下文创建失败时抛出
     * @note 切换 TLS 模式会重建证书上下文
     */
    void set_config(config cfg);

    /**
     * @brief 获取当前配置
     * @return 配置常量引用
     */
    NEFORCE_NODISCARD const config& get_config() const noexcept;

    /**
     * @brief 投递一封邮件
     * @param message 待投递邮件
     * @return 全部收件人均投递成功返回 true
     * @note 发件人为空或没有收件人的邮件会被直接拒绝
     */
    bool deliver(const smtp_message& message);

    /**
     * @brief 投递一封邮件并返回详细结果
     * @param message 待投递邮件
     * @return 包含状态、失败收件人与诊断信息的结果
     * @note 失败邮件仍会按配置写入投递队列
     */
    NEFORCE_NODISCARD delivery_result deliver_with_result(const smtp_message& message);

    /**
     * @brief 批量重试队列中已到期的条目
     * @param limit 本次最多处理的条目数，0 表示不限
     * @return 本次实际尝试处理的条目数量，队列为空或未配置队列时返回 0
     */
    size_t retry_due(size_t limit);

    /**
     * @brief 重试队列中所有到期条目
     * @return 本次实际尝试投递的条目数量
     * @note 已用尽尝试次数的条目会被跳过而不生成退信
     */
    size_t retry_once();
};

/** @} */ // SMTP

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_RELAY_HPP__
