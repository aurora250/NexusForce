#ifndef NEFORCE_NETWORK_SMTP_SMTP_CLIENT_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_CLIENT_HPP__

/**
 * @file smtp_client.hpp
 * @brief SMTP 客户端
 */

#include "NeForce/core/container/map.hpp"
#include "NeForce/network/dns/dns_resolver.hpp"
#include "NeForce/network/smtp/smtp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

class smtp_mime_message;

/**
 * @defgroup SMTP SMTP
 * @brief 简单邮件传输协议
 *
 * @section smtp_standards 对齐的国际标准
 * - **RFC 5321 / STD 10**：SMTP 核心协议
 *   https://www.rfc-editor.org/rfc/rfc5321.html
 * - **RFC 5322**：Internet 消息格式
 *   https://www.rfc-editor.org/rfc/rfc5322.html
 * - **RFC 1869**：ESMTP EHLO 扩展
 *   https://www.rfc-editor.org/rfc/rfc1869.html
 * - **RFC 1870**：SIZE 扩展
 *   https://www.rfc-editor.org/rfc/rfc1870.html
 * - **RFC 2920**：SMTP PIPELINING
 *   https://www.rfc-editor.org/rfc/rfc2920.html
 * - **RFC 3030**：CHUNKING/BDAT
 *   https://www.rfc-editor.org/rfc/rfc3030.html
 * - **RFC 3461 / RFC 3464**：DSN
 *   https://www.rfc-editor.org/rfc/rfc3461.html
 * - **RFC 6531 / RFC 6532**：SMTPUTF8 与国际化邮件头
 *   https://www.rfc-editor.org/rfc/rfc6531.html
 * - **RFC 3207**：STARTTLS 扩展
 *   https://www.rfc-editor.org/rfc/rfc3207.html
 * - **RFC 4954 / RFC 4616**：AUTH 与 SASL PLAIN
 *   https://www.rfc-editor.org/rfc/rfc4954.html
 * - **RFC 5802 / RFC 7677**：SCRAM-SHA-256 SASL 机制
 *   https://www.rfc-editor.org/rfc/rfc5802.html
 * - **RFC 7628**：OAUTHBEARER SASL 机制
 *   https://www.rfc-editor.org/rfc/rfc7628.html
 * - **RFC 2034 / RFC 3463**：增强状态码
 *   https://www.rfc-editor.org/rfc/rfc2034.html
 * - **RFC 8314**：邮件协议 TLS 使用建议
 *   https://www.rfc-editor.org/rfc/rfc8314.html
 * @{
 */

/**
 * @struct smtp_message
 * @brief SMTP邮件消息结构
 */
struct NEFORCE_API smtp_message {
    string from;                       ///< 发件人地址
    vector<string> to;                 ///< 收件人地址列表
    vector<string> cc;                 ///< 抄送地址列表
    vector<string> bcc;                ///< 密送地址列表
    string subject;                    ///< 邮件主题
    string body;                       ///< 邮件正文
    string raw_content;                ///< RFC 5322 消息，非空时客户端原样发送并保留 MIME 结构
    bool is_html = false;              ///< 是否为 HTML 格式
    map<string, string> extra_headers; ///< 额外邮件头
    bool smtp_utf8 = false;            ///< 使用 SMTPUTF8
    bool dsn_return_full = false;      ///< DSN RET=FULL
    bool dsn_return_headers = false;   ///< DSN RET=HDRS
    string dsn_envid;                  ///< DSN ENVID
    string dsn_notify;                 ///< DSN NOTIFY
    string dsn_orcpt;                  ///< DSN ORCPT，格式为 "rfc822;addr"
};

/**
 * @enum auth_method
 * @brief SMTP 认证方式
 */
enum class auth_method {
    none,         ///< 无认证
    plain,        ///< SASL PLAIN 认证
    login,        ///< SASL LOGIN 认证
    scram_sha256, ///< SCRAM-SHA-256 认证，password 为明文口令
    oauthbearer,  ///< OAUTHBEARER 认证，password 为 bearer token
    xoauth2       ///< XOAUTH2 认证，password 为 bearer token
};

/**
 * @enum tls_mode
 * @brief TLS连接模式
 */
enum class tls_mode {
    none,     ///< 明文连接
    implicit, ///< 隐式TLS
    starttls  ///< STARTTLS
};

/**
 * @struct starttls_result
 * @brief STARTTLS 升级结果
 */
struct starttls_result {
    bool upgraded = false;      ///< 是否成功升级
    string cipher_name;         ///< 当前密码套件
    string tls_version;         ///< TLS 版本
    bool peer_verified = false; ///< 对等方证书是否已验证
};


/**
 * @class smtp_client
 * @brief SMTP 客户端
 *
 * 支持明文、STARTTLS 与隐式 TLS、PLAIN/LOGIN/SCRAM-SHA-256/OAUTHBEARER/XOAUTH2 认证、
 * To/Cc/Bcc、SMTPUTF8、DSN、HTML 邮件与额外头部。
 *
 * @warning 明文 SMTP 或明文 AUTH 会暴露凭据，生产环境应使用 TLS
 */
class NEFORCE_API smtp_client final : public smtp_socket {
private:
    string server_domain_;              ///< EHLO 域名
    bool connected_ = false;            ///< 是否已连接
    tls_mode tls_mode_{tls_mode::none}; ///< TLS 模式
    vector<string> capabilities_;       ///< EHLO 能力
    smtp_response last_response_{};     ///< 最近一次同步响应

    void do_ehlo(const string& domain);
    smtp_response send_command(const string& cmd);
    smtp_response read_tracked();
    void expect_code(int expected, const string& cmd);
    void read_expect(int expected, const string& command);
    NEFORCE_NODISCARD string build_mail_command(const smtp_message& msg, size_t message_size) const;
    NEFORCE_NODISCARD string build_rcpt_command(const smtp_message& msg, const string& recipient) const;
    void validate_outgoing_message(const smtp_message& msg) const;
    void send_content(const smtp_message& envelope, const string& content);
    void send_bdat_content(const smtp_message& envelope, const string& content, size_t chunk_size);
    void do_scram_sha256(const string& username, const string& password);
    void do_oauthbearer(const string& username, const string& token);
    void do_xoauth2(const string& username, const string& token);
    void do_post_connect(const string& domain, tls_mode mode, const ssl_context* ctx, const string& sni_hostname);
    void open_and_connect(const ip_address& addr);

public:
    smtp_client();

    smtp_client(const smtp_client&) = delete;
    smtp_client& operator=(const smtp_client&) = delete;

    /**
     * @brief 从原生句柄构造
     * @param fd 原生 socket 句柄
     */
    explicit smtp_client(native_socket_type fd) noexcept;

    /**
     * @brief 连接 SMTP 服务器
     * @param addr 服务器 IP
     * @param domain EHLO 域名
     * @param mode TLS 模式
     * @param ctx SSL 上下文，mode != none 时必须提供
     * @param sni_hostname SNI 主机名
     * @throws smtp_exception 连接或握手失败时抛出
     */
    void connect(const ip_address& addr, const string& domain = "localhost", tls_mode mode = tls_mode::none,
                 const ssl_context* ctx = nullptr, const string& sni_hostname = "");

    /**
     * @brief 按域名连接 SMTP 服务器
     * @param hostname 服务器域名
     * @param port 端口
     * @param domain EHLO 域名
     * @param mode TLS 模式
     * @param dns DNS 解析器
     * @param ctx SSL 上下文
     * @param sni_hostname SNI 主机名
     * @throws smtp_exception DNS/连接失败时抛出
     */
    void connect(const string& hostname, ports port, const string& domain = "localhost", tls_mode mode = tls_mode::none,
                 dns::dns_resolver* dns = nullptr, const ssl_context* ctx = nullptr, const string& sni_hostname = "");

    /**
     * @brief 执行 STARTTLS 升级
     * @param ctx SSL 上下文
     * @param sni_hostname SNI 主机名
     * @return 升级结果
     * @throws smtp_exception 未连接或服务器拒绝时抛出
     */
    starttls_result starttls(const ssl_context& ctx, const string& sni_hostname = "");

    /**
     * @brief 发送 QUIT 并关闭连接
     */
    void disconnect();

    /**
     * @brief SMTP 认证
     * @param username 用户名
     * @param password 密码，SCRAM-SHA-256 时为明文口令，OAUTHBEARER/XOAUTH2 时为 bearer token
     * @param method 认证方式
     * @throws smtp_exception 未连接、服务器不支持该机制或认证失败时抛出
     * @throws value_exception 用户名/口令包含无法编码的字段时抛出
     */
    void authenticate(const string& username, const string& password, auth_method method = auth_method::plain);

    /**
     * @brief 发送邮件
     * @param msg 邮件消息
     * @throws smtp_exception 发送失败或服务器不支持 SMTPUTF8 时抛出
     * @throws value_exception 地址、主题或 ORCPT 格式非法时抛出
     */
    void send(const smtp_message& msg);

    /**
     * @brief 发送 MIME 邮件
     * @param msg MIME 消息
     * @throws smtp_exception 发送失败时抛出
     * @throws smtp_mime_exception 消息格式化失败时抛出
     * @throws value_exception 邮箱或邮件组成员地址为空、非法 UTF-8 时抛出
     */
    void send(const smtp_mime_message& msg);

    /**
     * @brief 使用 CHUNKING/BDAT 发送邮件
     * @param msg 邮件消息
     * @param chunk_size 每个 BDAT 块大小
     * @throws smtp_exception 服务器不支持 CHUNKING 或发送失败时抛出
     * @throws value_exception 地址、主题或 ORCPT 格式非法时抛出
     */
    void send_bdat(const smtp_message& msg, size_t chunk_size = 4096);

    /**
     * @brief 使用 CHUNKING/BDAT 发送 MIME 邮件
     * @param msg MIME 消息
     * @param chunk_size 每个 BDAT 块大小
     * @throws smtp_exception 服务器不支持 CHUNKING 或发送失败时抛出
     * @throws value_exception 邮箱或邮件组成员地址为空、非法 UTF-8 时抛出
     */
    void send_bdat(const smtp_mime_message& msg, size_t chunk_size = 4096);

    /**
     * @brief EHLO 能力列表
     * @return 大写能力首 token 列表
     */
    NEFORCE_NODISCARD const vector<string>& capabilities() const noexcept;

    /**
     * @brief 服务器是否声明某能力
     * @param name 能力名
     * @return 支持返回 true
     */
    NEFORCE_NODISCARD bool has_capability(string_view name) const;

    /**
     * @brief 最近一次同步命令收到的响应
     * @return 响应对象，含响应码、增强状态码与文本
     */
    NEFORCE_NODISCARD const smtp_response& last_response() const noexcept;

    /**
     * @brief 发送 NOOP
     */
    void noop();

    /**
     * @brief 是否已连接
     * @return 已连接返回 true
     */
    NEFORCE_NODISCARD bool is_connected() const noexcept;

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步连接 SMTP 服务器
     * @param addr 服务器 IP
     * @param domain EHLO 域名
     * @param mode TLS 模式
     * @param ssl_ctx SSL 上下文
     * @param sni_hostname SNI 主机名
     * @param slot 取消槽
     * @return 成功返回空，失败返回错误码
     */
    task<result<void>> async_connect(ip_address addr, string domain, tls_mode mode, const ssl_context* ssl_ctx,
                                     string sni_hostname, cancellation_slot slot = {});
#endif
};

/** @} */ // SMTP

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_CLIENT_HPP__
