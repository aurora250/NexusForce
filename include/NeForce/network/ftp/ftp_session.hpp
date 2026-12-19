#ifndef NEFORCE_NETWORK_FTP_FTP_SESSION_HPP__
#define NEFORCE_NETWORK_FTP_FTP_SESSION_HPP__

/**
 * @file ftp_session.hpp
 * @brief FTP 服务端会话
 *
 * 提供服务端控制连接的命令行读取、回复、显式 TLS 升级、被动监听器、
 * 主动数据连接校验、数据通道 TLS 会话复用，以及基于本地虚拟根目录的常用命令分派。
 */

#include "NeForce/core/file/path.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/network/ftp/ftp_data_channel.hpp"
#include "NeForce/network/ftp/ftp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

/**
 * @addtogroup FTP FTP
 * @{
 */

/**
 * @class ftp_session
 * @brief FTP 服务端控制会话
 *
 * 本类内置常用 RFC 959 命令分派，并把所有路径限制在 `config::root` 之下：
 * - 认证：USER/PASS/ACCT、匿名登录与自定义认证回调
 * - 目录：PWD/CWD/CDUP/MKD/RMD/LIST/NLST/MLSD/MLST
 * - 文件：RETR/STOR/APPE/REST/SIZE/MDTM/DELE/RNFR/RNTO
 * - 传输：TYPE A/I、PASV/EPSV/PORT/EPRT、AUTH TLS/PBSZ/PROT/CCC、客户端证书
 *
 * @warning 生产环境应设置 `require_tls` 或仅允许显式 TLS 后再放行 USER/PASS
 */
class NEFORCE_API ftp_session final : public ftp_socket {
public:
    /**
     * @struct config
     * @brief 会话配置
     */
    struct config {
        milliseconds data_timeout{30000};       ///< 主动/被动数据连接超时
        bool allow_active{true};                ///< 是否允许 PORT/EPRT 主动模式
        bool allow_passive{true};               ///< 是否允许 PASV/EPSV 被动模式
        bool require_data_tls{false};           ///< 是否要求数据连接先完成 TLS 握手
        path root;                              ///< 虚拟根目录；为空时使用当前工作目录
        string hostname{"localhost"};           ///< 问候与 STAT 中显示的主机名
        bool allow_anonymous{true};             ///< 是否允许 anonymous 登录
        bool read_only{false};                  ///< 是否禁止 STOR/APPE/DELE/RNFR/RNTO/MKD/RMD
        bool require_tls{false};                ///< 是否要求 USER/PASS 前完成 TLS
        bool require_client_certificate{false}; ///< 是否要求客户端证书验证通过
        bool enable_utf8{true};                 ///< 是否声明并校验 UTF-8 路径
        byte_size max_file_size;                ///< 单文件上传上限，0 表示不限制
    };

    /**
     * @brief 认证回调
     * @param username 用户名
     * @param password 口令
     * @param reason 失败原因，输出参数
     * @return 凭据有效返回 true
     */
    using authenticator_handler = function<bool(string_view username, string_view password, string& reason)>;

private:
    config config_{};
    optional<ftp_data_listener> passive_listener_;
    shared_ptr<tls_session> ctrl_session_;
    const ssl_context* tls_ctx_{nullptr};
    authenticator_handler authenticator_;
    bool last_data_session_reused_{false};

    bool authenticated_{false};
    string username_;
    string cwd_{"/"};
    path rename_from_path_;
    bool rename_pending_{false};
    uint64_t restart_offset_{0};
    uint64_t stou_counter_{0};
    bool utf8_enabled_{true};
    bool epsv_all_{false};
    bool explicit_tls_pending_{false};
    bool active_pending_{false};
    bool active_extended_{false};
    string active_argument_;
    transfer_mode transfer_mode_{transfer_mode::binary};

    void refresh_ctrl_session() noexcept;

    bool handle_command(const ftp_command& command);
    void handle_user(const ftp_command& command);
    void handle_pass(const ftp_command& command);
    void handle_type(const ftp_command& command);
    void handle_feat();
    void handle_pwd();
    void handle_cwd(const ftp_command& command);
    void handle_cdup();
    void handle_mkd(const ftp_command& command);
    void handle_rmd(const ftp_command& command);
    void handle_dele(const ftp_command& command);
    void handle_rnfr(const ftp_command& command);
    void handle_rnto(const ftp_command& command);
    void handle_size(const ftp_command& command);
    void handle_mdtm(const ftp_command& command);
    void handle_rest(const ftp_command& command);
    void handle_list(const ftp_command& command, bool names_only);
    void handle_mlsd(const ftp_command& command);
    void handle_mlst(const ftp_command& command);
    void handle_retr(const ftp_command& command);
    void handle_stor(const ftp_command& command, bool append_mode);
    void handle_pass_mode(const ftp_command& command, bool extended);
    void handle_auth(const ftp_command& command);
    void handle_ccc();
    void handle_stat(const ftp_command& command);

    NEFORCE_NODISCARD string virtual_path(string_view argument) const;
    NEFORCE_NODISCARD path resolve_path(string_view argument) const;
    NEFORCE_NODISCARD path resolve_existing(string_view argument, bool directory) const;
    NEFORCE_NODISCARD path resolve_any_existing(string_view argument) const;
    NEFORCE_NODISCARD path verify_parent_under_root(const path& target) const;
    NEFORCE_NODISCARD path server_root() const;
    NEFORCE_NODISCARD string parent_virtual(string_view path) const;
    NEFORCE_NODISCARD bool ensure_authenticated();
    NEFORCE_NODISCARD bool ensure_writable();
    void reset_login_state();
    void clear_data_pending() noexcept;
    NEFORCE_NODISCARD ftp_data_channel begin_data_transfer();
    void finish_data_transfer(ftp_data_channel& channel);
    NEFORCE_NODISCARD string list_line(string_view name, bool directory, uint64_t size, const path& physical) const;
    NEFORCE_NODISCARD string mlsx_line(string_view name, bool directory, uint64_t size, const path& physical) const;
    NEFORCE_NODISCARD string mlsx_facts(bool directory, uint64_t size, const path& physical) const;

public:
    /**
     * @brief 从已接受的 TCP socket 构造会话
     * @param sock TCP socket
     */
    explicit ftp_session(tcp_socket&& sock);

    ~ftp_session() override;

    ftp_session(const ftp_session&) = delete;
    ftp_session& operator=(const ftp_session&) = delete;

    ftp_session(ftp_session&& other) noexcept;
    ftp_session& operator=(ftp_session&& other) noexcept;

    /**
     * @brief 设置会话配置
     * @param cfg 配置
     */
    void set_config(config cfg) noexcept;

    /**
     * @brief 获取会话配置
     * @return 当前配置
     */
    NEFORCE_NODISCARD const config& get_config() const noexcept;

    /**
     * @brief 设置认证回调
     * @param auth 认证回调，为空时仅允许匿名登录
     */
    void set_authenticator(authenticator_handler auth);

    /**
     * @brief 设置显式/隐式 TLS 上下文
     * @param ctx TLS 上下文
     */
    void set_tls_context(const ssl_context& ctx) noexcept;

    /**
     * @brief 以隐式 TLS 启动会话
     * @throws ftp_exception 未设置 TLS 上下文时抛出
     * @throws ssl_exception 握手失败时抛出
     */
    void start_implicit_tls();

    /**
     * @brief 运行命令循环直到客户端退出或连接关闭
     * @throws ftp_exception 根目录无效时抛出
     */
    void run();

    /**
     * @brief 读取一条命令
     * @return 解析后的命令
     * @throws ftp_exception 连接关闭、命令为空或格式非法时抛出
     */
    NEFORCE_NODISCARD ftp_command read_command();

    /**
     * @brief 发送单行回复
     * @param code 回复码
     * @param message 回复文本
     */
    void reply(int code, const string& message);

    /**
     * @brief 发送单行回复
     * @param response 回复对象
     */
    void reply(const ftp_response& response);

    /**
     * @brief 发送多行回复
     * @param code 回复码
     * @param lines 至少两行
     */
    void reply_multiline(int code, const vector<string>& lines);

    /**
     * @brief 执行服务端 TLS 握手
     * @param ctx TLS 上下文
     * @throws ssl_exception 握手失败时抛出
     */
    void accept_tls(const ssl_context& ctx);

    /**
     * @brief 校验并使用客户端提供的数据连接保护级别
     * @param level PROT C 或 PROT P
     * @throws ftp_exception 控制连接未启用 TLS 时抛出
     */
    void set_data_protection(data_protection level);

    /**
     * @brief 进入被动模式并打开监听器
     * @param family 监听地址族
     * @return 监听端口
     * @throws socket_exception 绑定失败时抛出
     * @throws ftp_exception 配置禁止被动模式时抛出
     */
    ports enter_passive(ip_family family = ip_family::inet4);

    /**
     * @brief 发送 PASV 回复
     * @throws ftp_exception 未进入被动模式或地址不是 IPv4 时抛出
     */
    void reply_pasv();

    /**
     * @brief 发送 EPSV 回复
     * @throws ftp_exception 未进入被动模式时抛出
     */
    void reply_epsv();

    /**
     * @brief 接受被动模式数据连接
     * @param timeout 超时时间
     * @return 数据通道，超时返回空
     */
    NEFORCE_NODISCARD optional<ftp_data_channel> accept_data(milliseconds timeout);

    /**
     * @brief 建立主动模式数据连接
     * @param argument PORT 或 EPRT 参数
     * @param extended true 表示 EPRT
     * @return 已连接的数据通道
     * @throws ftp_exception 地址与控制连接对端不一致、未启用主动模式或连接失败时抛出
     */
    NEFORCE_NODISCARD ftp_data_channel open_active(string_view argument, bool extended);

    /**
     * @brief 在数据连接上执行服务端 TLS 握手
     * @param channel 数据通道
     * @throws ftp_exception 控制连接未启用 TLS 时抛出
     * @throws ssl_exception 握手失败时抛出
     */
    void start_data_tls(ftp_data_channel& channel);

    /**
     * @brief 是否要求数据连接 TLS
     * @return 配置值
     */
    NEFORCE_NODISCARD bool requires_data_tls() const noexcept;

    /**
     * @brief 最近一次数据连接是否复用了控制连接 TLS 会话
     * @return 复用返回 true
     */
    NEFORCE_NODISCARD bool data_session_reused() const noexcept;

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步执行服务端 TLS 握手
     */
    task<result<void>> async_accept_tls(const ssl_context& ctx, cancellation_slot slot = {});

    /**
     * @brief 异步以隐式 TLS 启动会话
     */
    task<result<void>> async_start_implicit_tls(cancellation_slot slot = {});

    /**
     * @brief 异步读取一条命令
     */
    task<result<ftp_command>> async_read_command(cancellation_slot slot = {});

    /**
     * @brief 异步发送单行回复
     */
    task<result<void>> async_reply(int code, const string& message, cancellation_slot slot = {});

    /**
     * @brief 异步接受被动数据连接
     */
    task<result<ftp_data_channel>> async_accept_data(cancellation_slot slot = {});

    /**
     * @brief 异步建立主动数据连接
     */
    task<result<ftp_data_channel>> async_open_active(string_view argument, bool extended, cancellation_slot slot = {});

    /**
     * @brief 异步在数据连接上执行服务端 TLS 握手
     */
    task<result<void>> async_start_data_tls(ftp_data_channel& channel, cancellation_slot slot = {});
#endif

    /**
     * @brief 是否已认证
     * @return 已登录返回 true
     */
    NEFORCE_NODISCARD bool is_authenticated() const noexcept;

    /**
     * @brief 当前虚拟工作目录
     * @return 绝对虚拟路径
     */
    NEFORCE_NODISCARD const string& current_directory() const noexcept;
};

/** @} */ // FTP

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_FTP_FTP_SESSION_HPP__
