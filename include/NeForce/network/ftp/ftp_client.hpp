#ifndef NEFORCE_NETWORK_FTP_FTP_CLIENT_HPP__
#define NEFORCE_NETWORK_FTP_FTP_CLIENT_HPP__

/**
 * @file ftp_client.hpp
 * @brief FTP 客户端
 *
 * 支持主动/被动数据连接、IPv4/IPv6、显式与隐式 FTPS、CCC、客户端证书、断点续传、
 * Unix/DOS LIST、NLST、RFC 3659 MLSD/MLST/MDTM/SIZE 与 FEAT。
 */

#include "NeForce/network/dns/dns_resolver.hpp"
#include "NeForce/network/ftp/ftp_data_channel.hpp"
#include "NeForce/network/ftp/ftp_list_parser.hpp"
#include "NeForce/network/ftp/ftp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

/**
 * @addtogroup FTP FTP
 * @{
 */

/**
 * @class ftp_client
 * @brief FTP 客户端
 * @warning 明文 FTP 会以明文传输凭据与数据，生产环境应使用 FTPS
 */
class NEFORCE_API ftp_client final : public ftp_socket {
public:
    using entry = ftp_list_entry;  ///< 目录项类型别名
    using tls_info = ftp_tls_info; ///< TLS 信息类型别名

    /**
     * @struct config
     * @brief 客户端配置
     */
    struct config {
        milliseconds connect_timeout{15000};   ///< 控制连接建立超时
        milliseconds control_timeout{15000};   ///< 控制连接读写超时
        milliseconds data_timeout{30000};      ///< 主动模式等待数据连接超时
        byte_size max_download_size;           ///< 单次下载上限，0 表示不限制
        bool require_tls_session_reuse{false}; ///< 是否强制数据连接复用控制连接 TLS 会话
    };

private:
    struct data_setup {
        bool listen{false};
        ftp_data_channel channel;
        ftp_data_listener listener;
    };

    struct control_session {
        void* value{nullptr};

        control_session() = default;
        ~control_session() {
            if (value != nullptr) {
                ssl_stream::free_session(value);
            }
        }

        control_session(const control_session&) = delete;
        control_session& operator=(const control_session&) = delete;

        control_session(control_session&& other) noexcept :
        value(exchange(other.value, nullptr)) {}

        control_session& operator=(control_session&& other) noexcept {
            if (addressof(other) != this) {
                reset();
                value = exchange(other.value, nullptr);
            }
            return *this;
        }

        void reset(void* session = nullptr) noexcept {
            if (value != nullptr) {
                ssl_stream::free_session(value);
            }
            value = session;
        }
    };

    bool connected_{false};
    bool tls_established_{false};
    tls_mode tls_mode_{tls_mode::none};
    string sni_host_;
    config config_{};

    transfer_mode transfer_mode_{transfer_mode::binary};
    data_connection_mode data_mode_{data_connection_mode::passive};
    string server_host_;
    ports server_port_{ports::ftp};
    string account_;

    vector<string> features_;
    bool features_known_{false};
    bool last_data_session_reused_{false};
    control_session ctrl_session_{};

    ftp_response send_command_once(const string& cmd);
    ftp_response send_command(const string& cmd);
    void expect_code(int expected, const string& cmd);

    void open_and_connect(const ip_address& addr);
    void do_ctrl_tls_handshake(const ssl_context& ctx);
    void do_post_connect();
    void reset_state() noexcept;

    data_setup prepare_data_setup();
    ftp_data_channel begin_transfer(const string& command);
    void start_data_tls(ftp_data_channel& channel);
    void finish_transfer(const string& command);

    vector<char> download_impl(const string& remote_path, uint64_t offset);
    void upload_impl(const string& remote_path, const char* data, size_t len, uint64_t offset, bool append);

#ifdef NEFORCE_STANDARD_20
    task<result<ftp_response>> async_send_command_once(const string& cmd, cancellation_slot slot);
    task<result<ftp_response>> async_send_command(const string& cmd, cancellation_slot slot);
    task<result<void>> async_expect_code(int expected, const string& cmd, cancellation_slot slot);
    task<result<void>> async_do_ctrl_tls_handshake(const ssl_context& ctx, cancellation_slot slot);
    task<result<void>> async_do_post_connect(cancellation_slot slot);
    task<result<data_setup>> async_prepare_data_setup(cancellation_slot slot);
    task<result<ftp_data_channel>> async_begin_transfer(const string& command, cancellation_slot slot);
    task<result<void>> async_start_data_tls(ftp_data_channel& channel, cancellation_slot slot);
    task<result<void>> async_finish_transfer(cancellation_slot slot);
    task<result<vector<char>>> async_download_impl(const string& remote_path, uint64_t offset, cancellation_slot slot);
    task<result<void>> async_upload_impl(const string& remote_path, const char* data, size_t len, uint64_t offset,
                                         bool append, cancellation_slot slot);
#endif

    NEFORCE_NODISCARD bool is_ascii() const noexcept;

public:
    ftp_client();

    ftp_client(ftp_client&& other) noexcept;
    ftp_client& operator=(ftp_client&& other) noexcept;

    ftp_client(const ftp_client&) = delete;
    ftp_client& operator=(const ftp_client&) = delete;

    ~ftp_client() override;

    /**
     * @brief 设置客户端配置
     * @param cfg 配置
     */
    void set_config(config cfg) noexcept;

    /**
     * @brief 获取客户端配置
     * @return 当前配置
     */
    NEFORCE_NODISCARD const config& get_config() const noexcept;

    /**
     * @brief 连接到 FTP 服务器
     * @param addr 服务器地址
     * @param mode TLS 模式
     * @param ctx TLS 上下文；显式或隐式 TLS 时必须提供
     * @param sni_hostname SNI 主机名
     * @throws ftp_exception 问候失败时抛出
     * @throws ssl_exception TLS 握手失败时抛出
     * @throws socket_exception 连接失败时抛出
     */
    void connect(const ip_address& addr, tls_mode mode = tls_mode::none, ssl_context* ctx = nullptr,
                 const string& sni_hostname = "");

    /**
     * @brief 解析主机名并连接
     * @param hostname 主机名或 IP 字符串
     * @param port 控制端口
     * @param mode TLS 模式
     * @param dns DNS 解析器，为空时使用内部默认解析器
     * @param ctx TLS 上下文
     * @param sni SNI 主机名，为空时使用 hostname
     * @throws ftp_exception DNS 解析失败或所有地址连接失败时抛出
     */
    void connect(const string& hostname, ports port = ports::ftp, tls_mode mode = tls_mode::none,
                 dns::dns_resolver* dns = nullptr, ssl_context* ctx = nullptr, const string& sni = "");

    /**
     * @brief 在已连接的控制通道上执行 AUTH TLS 升级
     * @param ctx TLS 上下文
     * @param sni_hostname SNI 主机名
     * @return 升级后的 TLS 信息
     * @throws ftp_exception 未连接、已启用 TLS 或认证失败时抛出
     */
    tls_info upgrade_tls(ssl_context& ctx, const string& sni_hostname = "");

    /**
     * @brief 断开连接
     * @note 尽可能发送 QUIT 并忽略其回复
     */
    void disconnect();

    /**
     * @brief 登录
     * @param username 用户名
     * @param password 口令
     * @param account 账户，服务器返回 332 时必填
     * @throws ftp_exception 登录失败时抛出
     */
    void login(const string& username, const string& password, const string& account = "");

    /**
     * @brief 匿名登录
     * @throws ftp_exception 登录失败时抛出
     */
    void login_anonymous();

    /**
     * @brief 设置传输表示类型
     * @param mode 传输模式
     * @throws ftp_exception 服务器拒绝 TYPE 时抛出
     */
    void set_transfer_mode(transfer_mode mode);

    /**
     * @brief 设置数据连接方向
     * @param mode 主动或被动模式
     */
    void set_data_connection_mode(data_connection_mode mode) noexcept;

    /**
     * @brief 设置数据连接保护级别
     * @param level PROT C 或 PROT P
     * @throws ftp_exception 控制连接未启用 TLS 或服务器拒绝时抛出
     */
    void set_data_protection(data_protection level);

    /**
     * @brief 显式启用或关闭 UTF-8 路径模式
     * @param enable true 表示 OPTS UTF8 ON
     * @throws ftp_exception 服务器拒绝时抛出
     */
    void set_utf8(bool enable);

    /**
     * @brief 通过 CCC 清除控制连接 TLS，保留数据连接保护设置
     * @throws ftp_exception 未连接、控制连接未启用 TLS 或服务器拒绝时抛出
     */
    void clear_command_channel();

    /**
     * @brief 获取 FEAT 特性列表
     * @return 特性行，服务器不支持 FEAT 时为空
     * @throws ftp_exception 服务器返回非 211/500/502 时抛出
     */
    vector<string> feat();

    /**
     * @brief 已缓存的 FEAT 特性列表
     * @return 特性行
     */
    NEFORCE_NODISCARD const vector<string>& features() const noexcept;

    /**
     * @brief 查询缓存的 FEAT 特性
     * @param name 特性名
     * @return 支持返回 true
     */
    NEFORCE_NODISCARD bool supports_feature(string_view name) const noexcept;

    /**
     * @brief 获取服务器系统类型
     * @return SYST 回复文本
     * @throws ftp_exception 服务器拒绝时抛出
     */
    NEFORCE_NODISCARD string syst();

    /**
     * @brief 获取当前工作目录
     * @return 目录路径
     * @throws ftp_exception PWD 失败或回复格式非法时抛出
     */
    NEFORCE_NODISCARD string pwd();

    /**
     * @brief 切换工作目录
     * @param path 目录路径
     * @throws ftp_exception 切换失败时抛出
     */
    void cwd(const string& path);

    /**
     * @brief 切换到上级目录
     * @throws ftp_exception 切换失败时抛出
     */
    void cdup();

    /**
     * @brief 创建目录
     * @param path 目录路径
     * @throws ftp_exception 创建失败时抛出
     */
    void mkdir(const string& path);

    /**
     * @brief 删除目录
     * @param path 目录路径
     * @throws ftp_exception 删除失败时抛出
     */
    void rmdir(const string& path);

    /**
     * @brief 列出目录
     * @param path 目录路径，为空表示当前目录
     * @return 目录项列表
     * @throws ftp_exception 传输失败时抛出
     */
    NEFORCE_NODISCARD vector<entry> list(const string& path = "");

    /**
     * @brief 列出名称
     * @param path 目录路径，为空表示当前目录
     * @return 名称列表
     * @throws ftp_exception 传输失败时抛出
     */
    NEFORCE_NODISCARD vector<string> nlst(const string& path = "");

    /**
     * @brief 机器可解析目录列表
     * @param path 目录路径，为空表示当前目录
     * @return 目录项列表
     * @throws ftp_exception 服务器不支持 MLSD 或传输失败时抛出
     */
    NEFORCE_NODISCARD vector<entry> mlsd(const string& path = "");

    /**
     * @brief 单对象列表
     * @param path 文件或目录路径
     * @return 目录项
     * @throws ftp_exception 服务器不支持 MLST 或回复非法时抛出
     */
    NEFORCE_NODISCARD entry mlst(const string& path);

    /**
     * @brief 获取文件大小
     * @param remote_path 远程路径
     * @return 字节数
     * @throws ftp_exception 服务器拒绝、回复非数字或当前不是二进制模式时抛出=
     */
    NEFORCE_NODISCARD uint64_t file_size(const string& remote_path);

    /**
     * @brief 获取文件修改时间
     * @param remote_path 远程路径
     * @return RFC 3659 `YYYYMMDDHHMMSS[.sss]` 时间串
     * @throws ftp_exception 服务器拒绝时抛出
     */
    NEFORCE_NODISCARD string modified_time(const string& remote_path);

    /**
     * @brief 重命名文件
     * @param from 原路径
     * @param to 新路径
     * @throws ftp_exception 重命名失败时抛出
     */
    void rename(const string& from, const string& to);

    /**
     * @brief 删除文件
     * @param remote_path 远程路径
     * @throws ftp_exception 删除失败时抛出
     */
    void remove(const string& remote_path);

    /**
     * @brief 下载文件
     * @param remote_path 远程路径
     * @return 文件内容
     * @throws ftp_exception 下载失败时抛出
     */
    NEFORCE_NODISCARD vector<char> download(const string& remote_path);

    /**
     * @brief 断点续传下载
     * @param remote_path 远程路径
     * @param offset 起始字节偏移
     * @return 从偏移开始的内容
     * @throws ftp_exception 非二进制模式、偏移非法或下载失败时抛出
     */
    NEFORCE_NODISCARD vector<char> download_resume(const string& remote_path, uint64_t offset);

    /**
     * @brief 上传文件
     * @param remote_path 远程路径
     * @param data 数据指针
     * @param len 数据长度
     * @throws ftp_exception 上传失败时抛出
     */
    void upload(const string& remote_path, const char* data, size_t len);

    /**
     * @brief 断点续传上传
     * @param remote_path 远程路径
     * @param data 数据指针
     * @param len 数据长度
     * @param offset 起始字节偏移
     * @throws ftp_exception 非二进制模式、偏移非法或上传失败时抛出
     */
    void upload_resume(const string& remote_path, const char* data, size_t len, uint64_t offset);

    /**
     * @brief 追加写入文件
     * @param remote_path 远程路径
     * @param data 数据指针
     * @param len 数据长度
     * @throws ftp_exception 上传失败时抛出
     */
    void append(const string& remote_path, const char* data, size_t len);

    /**
     * @brief 发送 NOOP
     * @throws ftp_exception 服务器拒绝时抛出
     */
    void noop();

#ifdef NEFORCE_STANDARD_20

    /**
     * @brief 异步连接 FTP 服务器
     * @param addr 服务器地址
     * @param mode TLS 模式
     * @param ctx TLS 上下文
     * @param sni_hostname SNI 主机名
     * @param slot 取消槽
     * @return 成功返回空，失败返回错误码
     */
    task<result<void>> async_connect(const ip_address& addr, tls_mode mode = tls_mode::none, ssl_context* ctx = nullptr,
                                     const string& sni_hostname = "", cancellation_slot slot = {});

    /**
     * @brief 异步登录
     * @param username 用户名
     * @param password 口令
     * @param account 账户
     * @param slot 取消槽
     * @return 成功返回空，失败返回错误码
     */
    task<result<void>> async_login(const string& username, const string& password, const string& account = "",
                                   cancellation_slot slot = {});

    /**
     * @brief 异步断开连接
     * @param slot 取消槽
     * @return 成功返回空，失败返回错误码
     */
    task<result<void>> async_disconnect(cancellation_slot slot = {});

    /**
     * @brief 异步设置传输表示类型
     * @param mode 传输模式
     * @param slot 取消槽
     * @return 成功返回空，失败返回错误码
     */
    task<result<void>> async_set_transfer_mode(transfer_mode mode, cancellation_slot slot = {});

    /**
     * @brief 异步设置数据保护级别
     * @param level PROT C/P
     * @param slot 取消槽
     * @return 成功返回空，失败返回错误码
     */
    task<result<void>> async_set_data_protection(data_protection level, cancellation_slot slot = {});

    /**
     * @brief 异步显式开关 UTF-8 路径模式
     * @param enable 是否启用 UTF-8 路径模式
     * @param slot 取消槽
     */
    task<result<void>> async_set_utf8(bool enable, cancellation_slot slot = {});

    /**
     * @brief 异步清除控制连接 TLS
     * @param slot 取消槽
     * @return 成功返回空，失败返回错误码
     */
    task<result<void>> async_clear_command_channel(cancellation_slot slot = {});

    /**
     * @brief 异步获取 FEAT 特性
     * @param slot 取消槽
     * @return 特性行，失败返回错误码
     */
    task<result<vector<string>>> async_feat(cancellation_slot slot = {});

    /**
     * @brief 异步获取 SYST
     * @param slot 取消槽
     * @return 系统类型，失败返回错误码
     */
    task<result<string>> async_syst(cancellation_slot slot = {});

    /**
     * @brief 异步获取当前目录
     * @param slot 取消槽
     * @return 目录路径，失败返回错误码
     */
    task<result<string>> async_pwd(cancellation_slot slot = {});

    task<result<void>> async_cwd(const string& path, cancellation_slot slot = {});
    task<result<void>> async_cdup(cancellation_slot slot = {});
    task<result<void>> async_mkdir(const string& path, cancellation_slot slot = {});
    task<result<void>> async_rmdir(const string& path, cancellation_slot slot = {});
    task<result<vector<entry>>> async_list(const string& path = "", cancellation_slot slot = {});
    task<result<vector<string>>> async_nlst(const string& path = "", cancellation_slot slot = {});
    task<result<vector<entry>>> async_mlsd(const string& path = "", cancellation_slot slot = {});
    task<result<entry>> async_mlst(const string& path, cancellation_slot slot = {});
    task<result<uint64_t>> async_file_size(const string& remote_path, cancellation_slot slot = {});
    task<result<string>> async_modified_time(const string& remote_path, cancellation_slot slot = {});
    task<result<void>> async_rename(const string& from, const string& to, cancellation_slot slot = {});
    task<result<void>> async_remove(const string& remote_path, cancellation_slot slot = {});
    task<result<vector<char>>> async_download(const string& remote_path, cancellation_slot slot = {});
    task<result<vector<char>>> async_download_resume(const string& remote_path, uint64_t offset,
                                                     cancellation_slot slot = {});
    task<result<void>> async_upload(const string& remote_path, const char* data, size_t len,
                                    cancellation_slot slot = {});
    task<result<void>> async_upload_resume(const string& remote_path, const char* data, size_t len, uint64_t offset,
                                           cancellation_slot slot = {});
    task<result<void>> async_append(const string& remote_path, const char* data, size_t len,
                                    cancellation_slot slot = {});
    task<result<void>> async_noop(cancellation_slot slot = {});
#endif

    /**
     * @brief 是否已连接
     * @return 控制连接打开且已完成问候返回 true
     */
    NEFORCE_NODISCARD bool is_connected() const noexcept;

    /**
     * @brief 获取 TLS 状态
     * @return TLS 信息快照
     */
    NEFORCE_NODISCARD tls_info get_tls_info() const override;
};

/** @} */ // FTP

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_FTP_FTP_CLIENT_HPP__
