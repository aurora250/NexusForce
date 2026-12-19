#ifndef NEFORCE_NETWORK_FTP_FTP_SOCKET_HPP__
#define NEFORCE_NETWORK_FTP_FTP_SOCKET_HPP__

/**
 * @file ftp_socket.hpp
 * @brief FTP 控制连接传输基类
 *
 * 提供 CRLF 行读取、RFC 959 回复解析与编码、TLS 升级入口以及
 * 数据连接复用所需的控制会话导出能力。
 */

#include "NeForce/network/ftp/ftp_protocol.hpp"
#include "NeForce/network/ssl/ssl_stream.hpp"
#include "NeForce/network/tcp/tcp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

/**
 * @addtogroup FTP FTP
 * @{
 */

/**
 * @class ftp_socket
 * @brief FTP 控制连接共享传输基类
 *
 * 承载 FTP 控制连接能力：
 * - 原始字节读写与 TLS 状态
 * - 受长度限制的 CRLF 行读取
 * - 单行与多行回复解析、回复编码
 * - 客户端/服务端 TLS 握手入口
 * - 控制连接 TLS 会话导出
 */
class NEFORCE_API ftp_socket : public tcp_socket {
public:
    static constexpr auto max_line_length = ftp_limits::max_reply_line;       ///< 单行最大字节数
    static constexpr size_t max_response_lines = ftp_limits::max_reply_lines; ///< 单条回复最大行数

protected:
    bool tls_active_{false};              ///< 控制连接是否已启用 TLS
    ssl_stream ctrl_ssl_;                 ///< 控制连接 TLS 流
    const ssl_context* ssl_ctx_{nullptr}; ///< 当前 TLS 上下文，不持有所有权
    bool data_tls_{false};                ///< 数据连接是否启用 TLS

    char buffer_[max_line_length.bytes()]{};     ///< 控制连接读取缓冲
    size_t buffer_pos_{0};                       ///< 当前缓冲读位置
    size_t buffer_size_{0};                      ///< 当前缓冲有效长度
    byte_size max_line_length_{max_line_length}; ///< 当前行长度上限

    ftp_socket();

    ftp_socket(ftp_socket&& other) noexcept;
    ftp_socket& operator=(ftp_socket&& other) noexcept;

    /**
     * @brief 从原生句柄构造
     * @param fd 原生 socket 句柄
     */
    explicit ftp_socket(native_socket_type fd) noexcept;

    ssize_t ctrl_send(const char* data, size_t len);
    ssize_t ctrl_recv(char* buf, size_t len);

    /**
     * @brief 读取一行控制文本
     * @param out 输出文本，不含 CRLF
     * @return 成功返回 true
     * @throws ftp_exception 行长度超过上限时抛出
     */
    bool ctrl_read_line(string& out);

    /**
     * @brief 读取一条完整回复
     * @param max_lines 最大行数
     * @return 解析后的回复
     * @throws ftp_exception 连接关闭或回复格式非法时抛出
     */
    ftp_response read_response(size_t max_lines = max_response_lines);

    /**
     * @brief 发送单行回复
     * @param code 回复码
     * @param msg 回复文本
     * @throws ftp_exception 回复码非法或发送失败时抛出
     */
    void send_response(int code, const string& msg);

    /**
     * @brief 发送单行回复
     * @param resp 回复对象
     * @throws ftp_exception 回复码非法或发送失败时抛出
     */
    void send_response(const ftp_response& resp);

    /**
     * @brief 发送多行回复
     * @param code 回复码
     * @param lines 至少两行，首行与末行由本方法添加回复码
     * @throws ftp_exception 行数不足、回复码非法或发送失败时抛出
     */
    void send_multiline_response(int code, const vector<string>& lines);

    void clear_buffer();

    void prepare_client_tls(const ssl_context& ctx, const string& sni_hostname);
    void prepare_server_tls(const ssl_context& ctx);
    void connect_tls();
    void accept_tls();
    void reset_tls() noexcept;

    /**
     * @brief 清除控制连接 TLS 并保留数据连接 TLS 配置
     */
    void drop_control_tls() noexcept;

    NEFORCE_NODISCARD shared_ptr<tls_session> export_tls_session() const noexcept;

#ifdef NEFORCE_STANDARD_20
    task<result<size_t>> async_ctrl_send(memory_view<const char> data, cancellation_slot slot);
    task<result<size_t>> async_ctrl_recv(memory_view<char> data, cancellation_slot slot);
    task<result<bool>> async_ctrl_read_line(string& out, cancellation_slot slot);
    task<result<ftp_response>> async_read_response(cancellation_slot slot, size_t max_lines = max_response_lines);
    task<result<void>> async_write_all(string_view data, cancellation_slot slot);
#endif

public:
    ~ftp_socket() override;

    ftp_socket(const ftp_socket&) = delete;
    ftp_socket& operator=(const ftp_socket&) = delete;

    /**
     * @brief TLS 是否已在控制连接激活
     * @return 已激活返回 true
     */
    NEFORCE_NODISCARD bool is_tls_active() const noexcept;

    /**
     * @brief 数据连接是否协商为私有保护
     * @return PROT P 已启用返回 true
     */
    NEFORCE_NODISCARD bool is_data_protected() const noexcept;

    /**
     * @brief 获取控制连接 TLS 状态
     * @return TLS 信息快照
     */
    NEFORCE_NODISCARD virtual ftp_tls_info get_tls_info() const;

    /**
     * @brief 设置单行读取上限
     * @param limit 字节上限，0 表示恢复默认
     */
    void set_max_line_length(byte_size limit) noexcept;
};

/** @} */ // FTP

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_FTP_FTP_SOCKET_HPP__
