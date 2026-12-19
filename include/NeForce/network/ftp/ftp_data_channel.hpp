#ifndef NEFORCE_NETWORK_FTP_FTP_DATA_CHANNEL_HPP__
#define NEFORCE_NETWORK_FTP_FTP_DATA_CHANNEL_HPP__

/**
 * @file ftp_data_channel.hpp
 * @brief FTP 数据连接协商与传输
 *
 * 提供 PASV/EPSV/PORT/EPRT 参数解析与格式化、数据连接封装、
 * RFC 4217 数据通道 TLS 会话复用以及被动监听器。
 */

#include "NeForce/core/time/duration.hpp"
#include "NeForce/network/ftp/ftp_protocol.hpp"
#include "NeForce/network/ssl/ssl_stream.hpp"
#include "NeForce/network/tcp/tcp_acceptor.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

/**
 * @addtogroup FTP FTP
 * @{
 */

/**
 * @class ftp_data_channel
 * @brief FTP 数据连接
 */
class NEFORCE_API ftp_data_channel {
private:
    tcp_socket socket_;
    ssl_stream tls_;
    native_socket_type tls_fd_{invalid_socket};
    bool tls_active_{false};
    bool open_{false};

public:
    ftp_data_channel();

    /**
     * @brief 从已连接的 TCP socket 构造
     * @param sock TCP socket
     */
    explicit ftp_data_channel(tcp_socket&& sock) noexcept;

    ftp_data_channel(const ftp_data_channel&) = delete;
    ftp_data_channel& operator=(const ftp_data_channel&) = delete;

    ftp_data_channel(ftp_data_channel&& other) noexcept;
    ftp_data_channel& operator=(ftp_data_channel&& other) noexcept;

    ~ftp_data_channel();

    /**
     * @brief 以客户端身份启动数据通道 TLS
     * @param ctx TLS 上下文
     * @param sni_hostname SNI 主机名，可为空
     * @param session 控制连接导出的可复用会话
     * @throws ssl_exception 握手失败时抛出
     */
    void start_tls_client(const ssl_context& ctx, const string& sni_hostname = "",
                          shared_ptr<tls_session> session = nullptr);

    /**
     * @brief 以服务端身份启动数据通道 TLS
     * @param ctx TLS 上下文
     * @param session 控制连接导出的可复用会话
     * @throws ssl_exception 握手失败时抛出
     */
    void start_tls_server(const ssl_context& ctx, shared_ptr<tls_session> session = nullptr);

    /**
     * @brief 读取数据连接全部内容
     * @param max_size 最大读取字节数，0 表示不限制
     * @return 读取的数据
     * @throws ftp_exception 超出上限或读取失败时抛出
     */
    NEFORCE_NODISCARD vector<char> read_all(byte_size max_size = 0_B);

    /**
     * @brief 写入数据连接全部内容
     * @param data 数据指针
     * @param len 数据长度
     * @throws ftp_exception 写入失败时抛出
     */
    void write_all(const char* data, size_t len);

    /**
     * @brief 写入数据连接全部内容
     * @param data 数据
     * @throws ftp_exception 写入失败时抛出
     */
    void write_all(string_view data) { write_all(data.data(), data.size()); }

    /**
     * @brief 关闭数据连接
     */
    void close() noexcept;

    /**
     * @brief 数据连接是否打开
     * @return 打开返回 true
     */
    NEFORCE_NODISCARD bool is_open() const noexcept { return open_; }

    /**
     * @brief 数据连接是否启用 TLS
     * @return 启用返回 true
     */
    NEFORCE_NODISCARD bool is_tls_active() const noexcept { return tls_active_; }

    /**
     * @brief 最近一次 TLS 握手是否复用了控制连接会话
     * @return 复用返回 true
     */
    NEFORCE_NODISCARD bool session_reused() const noexcept { return tls_active_ && tls_.session_reused(); }

    /**
     * @brief 获取底层 TCP socket
     * @return TCP socket 引用
     */
    NEFORCE_NODISCARD tcp_socket& socket() noexcept { return socket_; }

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步以客户端身份启动数据通道 TLS
     */
    task<result<void>> async_start_tls_client(const ssl_context& ctx, const string& sni_hostname,
                                              shared_ptr<tls_session> session, cancellation_slot slot = {});

    /**
     * @brief 异步以服务端身份启动数据通道 TLS
     */
    task<result<void>> async_start_tls_server(const ssl_context& ctx, shared_ptr<tls_session> session,
                                              cancellation_slot slot = {});

    /**
     * @brief 异步读取数据连接全部内容
     */
    task<result<vector<char>>> async_read_all(size_t max_size, cancellation_slot slot = {});

    /**
     * @brief 异步写入数据连接全部内容
     */
    task<result<void>> async_write_all(string_view data, cancellation_slot slot = {});
#endif
};


/**
 * @brief 解析 PASV 回复中的端口
 * @param message 227 回复文本
 * @return 成功返回端口，格式非法返回空
 */
NEFORCE_NODISCARD NEFORCE_API optional<ports> parse_pasv_port(string_view message);

/**
 * @brief 解析 EPSV 回复中的端口
 * @param message 229 回复文本
 * @return 成功返回端口，格式非法返回空
 */
NEFORCE_NODISCARD NEFORCE_API optional<ports> parse_epsv_port(string_view message);

/**
 * @brief 构造 PORT 命令参数
 * @param address 本地地址
 * @param port 本地端口
 * @return `h1,h2,h3,h4,p1,p2`
 * @throws ftp_exception 地址不是 IPv4 或端口无效时抛出
 */
NEFORCE_NODISCARD NEFORCE_API string format_port_argument(const ip_address& address, ports port);

/**
 * @brief 构造 EPRT 命令参数
 * @param address 本地地址
 * @param port 本地端口
 * @return `|1|a.b.c.d|port|` 或 `|2|ipv6|port|`
 * @throws ftp_exception 端口无效时抛出
 */
NEFORCE_NODISCARD NEFORCE_API string format_eprt_argument(const ip_address& address, ports port);

/**
 * @brief 解析 PORT 命令参数
 * @param argument 命令参数
 * @param address 输出地址
 * @return 合法返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool parse_port_argument(string_view argument, ip_address& address);

/**
 * @brief 解析 EPRT 命令参数
 * @param argument 命令参数
 * @param address 输出地址
 * @return 合法返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool parse_eprt_argument(string_view argument, ip_address& address);


/**
 * @class ftp_data_listener
 * @brief 被动模式数据连接监听器
 */
class NEFORCE_API ftp_data_listener {
private:
    tcp_acceptor acceptor_;
    ip_family family_{ip_family::inet4};

public:
    ftp_data_listener();

    ftp_data_listener(const ftp_data_listener&) = delete;
    ftp_data_listener& operator=(const ftp_data_listener&) = delete;

    ftp_data_listener(ftp_data_listener&& other) noexcept;
    ftp_data_listener& operator=(ftp_data_listener&& other) noexcept;

    /**
     * @brief 打开监听器
     * @param family 地址族
     * @param bind_address 绑定地址
     * @throws socket_exception 绑定失败时抛出
     */
    void open(ip_family family = ip_family::inet4, const ip_address& bind_address = ip_address{});

    /**
     * @brief 监听端口
     * @return 本地端口
     */
    NEFORCE_NODISCARD ports local_port() const;

    /**
     * @brief 在超时内接受一个数据连接
     * @param timeout 超时时间
     * @return 已连接的数据通道
     * @throws socket_exception 接受失败时抛出
     */
    NEFORCE_NODISCARD optional<ftp_data_channel> accept(milliseconds timeout);

    /**
     * @brief 关闭监听器
     */
    void close() noexcept;

    /**
     * @brief 监听器是否打开
     * @return 打开返回 true
     */
    NEFORCE_NODISCARD bool is_open() const noexcept;

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步接受数据连接
     */
    task<result<ftp_data_channel>> async_accept(cancellation_slot slot = {});
#endif
};

/** @} */ // FTP

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_FTP_FTP_DATA_CHANNEL_HPP__
