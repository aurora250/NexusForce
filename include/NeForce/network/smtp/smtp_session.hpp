#ifndef NEFORCE_NETWORK_SMTP_SMTP_SESSION_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_SESSION_HPP__

/**
 * @file smtp_session.hpp
 * @brief SMTP 服务端会话
 *
 * 服务端问候、EHLO/HELO、AUTH、MAIL/RCPT/DATA、DATA 去点、大小/收件人限制。
 */

#include "NeForce/network/smtp/smtp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

/**
 * @struct smtp_transaction
 * @brief 一次 SMTP 邮件事务
 */
struct NEFORCE_API smtp_transaction {
    string from;               ///< 反向路径（MAIL FROM）
    vector<string> recipients; ///< 正向路径（RCPT TO）
    string data;               ///< DATA 内容（已去点，包含头部与正文）
    string helo_domain;        ///< 客户端 EHLO/HELO 域名
    string remote_address;     ///< 客户端地址
    bool smtp_utf8{false};     ///< 使用了 SMTPUTF8
    string dsn_ret;            ///< DSN RET 参数
    string dsn_envid;          ///< DSN ENVID 参数
    vector<string> dsn_notify; ///< 每个收件人的 DSN NOTIFY
};

/**
 * @class smtp_session
 * @brief SMTP 服务端会话
 */
class NEFORCE_API smtp_session final : public smtp_socket {
public:
    /**
     * @struct config
     * @brief 会话配置
     */
    struct config {
        string hostname{"localhost"};              ///< 服务端问候/EHLO 域名
        size_t max_message_size{10 * 1024 * 1024}; ///< DATA 最大字节数
        size_t max_recipients{100};                ///< 每事务最大收件人数
        size_t max_command_line{512};              ///< 命令行最大长度
        size_t max_data_line{1000};                ///< DATA 行最大长度
        milliseconds timeout{300000};              ///< 单次读写超时
        bool require_starttls{false};              ///< MAIL 前是否要求 TLS
        bool require_auth{false};                  ///< MAIL 前是否要求认证
        bool allow_plaintext_auth{false};          ///< 是否允许非 TLS 上执行 AUTH
        bool enable_pipelining{true};              ///< 是否声明 PIPELINING
        bool enable_chunking{true};                ///< 是否声明 CHUNKING/BDAT
        bool enable_dsn{true};                     ///< 是否声明 DSN
        bool enable_smtputf8{true};                ///< 是否声明 SMTPUTF8
        bool require_client_certificate{false};    ///< 是否要求 TLS 客户端证书
    };

    /**
     * @brief 认证回调
     * @param username 用户名
     * @param password 密码
     * @return 凭据有效返回 true
     */
    using authenticator_handler = function<bool(string_view username, string_view password)>;

    /**
     * @brief 邮件提交回调
     * @param trans 邮件事务
     */
    using message_handler = function<void(const smtp_transaction& trans)>;

    /**
     * @brief 邮件安全过滤回调
     * @param trans 邮件事务
     * @param reason 响应文本
     * @return 返回 false 时服务器以 550 拒绝邮件
     */
    using message_filter = function<bool(const smtp_transaction& trans, string& reason)>;

public:
    /**
     * @brief 构造函数
     * @param sock 已接受的 TCP socket
     * @param cfg 会话配置
     * @param ctx 异步执行上下文
     */
    explicit smtp_session(tcp_socket&& sock, config cfg = config(), reactor* ctx = nullptr);

    /**
     * @brief 设置 STARTTLS 服务端上下文
     * @param ctx SSL 上下文，nullptr 表示不提供 STARTTLS
     */
    void set_tls_context(const ssl_context* ctx) noexcept;

    /**
     * @brief 设置认证回调
     * @param auth 认证回调，空表示不提供 AUTH
     */
    void set_authenticator_handler(authenticator_handler auth) noexcept;

    /**
     * @brief 设置邮件提交回调
     * @param handler 提交回调
     */
    void set_message_handler(message_handler handler) noexcept;

    /**
     * @brief 设置邮件安全过滤回调
     * @param filter 过滤回调
     */
    void set_message_filter(message_filter filter) noexcept;

    /**
     * @brief 运行会话直到 QUIT/断开
     * @throws smtp_exception 协议或 I/O 失败时抛出
     */
    void run();

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 在 reactor 协程中异步运行会话直到 QUIT/断开
     * @param slot 取消槽
     * @return 正常结束返回空；I/O 错误、取消、协议越限返回错误码
     * @note 必须由 reactor 协程驱动，命令回复与 DATA/BDAT 读取全部异步完成
     * @warning 不要与阻塞的 run() 混用同一会话对象
     */
    task<result<void>> run_async(cancellation_slot slot = {});
#endif

    /**
     * @brief 在隐式 TLS 连接上立即执行服务端握手
     * @throws smtp_exception 未配置 TLS 上下文或握手失败时抛出
     */
    void start_implicit_tls();

    /**
     * @brief 最近一次成功 DATA 事务
     * @return 事务内容
     */
    NEFORCE_NODISCARD const smtp_transaction& last_transaction() const noexcept;

    /**
     * @brief 当前会话是否已认证
     * @return 已认证返回 true
     */
    NEFORCE_NODISCARD bool is_authenticated() const noexcept;

private:
    config config_;
    const ssl_context* tls_ctx_{nullptr};
    authenticator_handler authenticator_;
    message_handler message_handler_;
    message_filter message_filter_;
    smtp_transaction transaction_;
    smtp_transaction last_transaction_;
    string helo_domain_;
    bool authenticated_{false};
    bool mail_from_set_{false};
    bool too_large_{false};
#ifdef NEFORCE_STANDARD_20
    bool async_mode_{false};
    string pending_output_;
#endif

    bool handle_command(const string& line);
    void handle_ehlo(const string& argument);
    void handle_helo(const string& argument);
    void handle_mail(const string& argument);
    void handle_rcpt(const string& argument);
    void handle_data();
    void handle_bdat(const string& argument);
    void finish_message();
    void handle_auth(const string& argument);
    void handle_starttls();
    void handle_rset();
    void reset_transaction();
    void send_multiline(int code, const vector<string>& lines);
    void reply(int code, string_view text);
    NEFORCE_NODISCARD string parse_path(const string& argument, string_view prefix) const;
    void apply_client_certificate_policy();

#ifdef NEFORCE_STANDARD_20
    void queue_response(int code, string_view message);
    task<result<void>> flush_output(cancellation_slot slot);
    task<result<bool>> async_handle_command(const string& line, cancellation_slot slot);
    task<result<void>> async_handle_data(cancellation_slot slot);
    task<result<void>> async_handle_bdat(const string& argument, cancellation_slot slot);
    task<result<void>> async_handle_auth(const string& argument, cancellation_slot slot);
    task<result<void>> async_handle_starttls(cancellation_slot slot);
#endif
};

/** @} */ // SMTP

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_SESSION_HPP__
