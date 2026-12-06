#ifndef NEFORCE_NETWORK_SMTP_SMTP_SOCKET_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_SOCKET_HPP__

/**
 * @file smtp_socket.hpp
 * @brief SMTP 传输基类
 *
 * 提供 CRLF 行读取、多行响应解析、增强状态码提取、响应编码与客户端/服务端 TLS 握手入口。
 */

#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/network/ssl/ssl_stream.hpp"
#include "NeForce/network/tcp/tcp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct smtp_exception
 * @brief SMTP操作异常类
 */
NEFORCE_ERROR_BUILD_NETWORK_CLASS(smtp_exception, "SMTP Operation Failed.")

/** @} */ // Exceptions

NEFORCE_BEGIN_SMTP__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

/**
 * @struct smtp_response
 * @brief SMTP 响应
 */
struct smtp_response {
    int code{0};            ///< 三位响应码
    string enhanced_status; ///< 可选增强状态码，未提供时为空
    string message;         ///< 响应文本

    /**
     * @brief 是否为成功响应
     * @return 2xx/3xx 返回 true
     */
    NEFORCE_NODISCARD bool is_success() const noexcept { return code >= 200 && code < 400; }
};

/**
 * @class smtp_socket
 * @brief SMTP 共享传输基类
 *
 * 承载方向无关的 SMTP 行协议能力：
 * - 原始字节读写与 TLS 状态
 * - CRLF 行读取与长度限制
 * - 多行响应解析、RFC 2034 增强状态码提取与响应编码
 * - 客户端/服务端 TLS 握手入口
 * - 异步读写原语
 */
class NEFORCE_API smtp_socket : public ip_socket {
public:
    static constexpr auto max_line_length = 8_KB; ///< 默认最大行长度

protected:
    bool tls_active_{false}; ///< TLS 是否已激活
    ssl_stream ssl_;         ///< SSL 流对象
    reactor* ctx_{nullptr};  ///< 异步执行上下文

    char read_buffer_[4096]{}; ///< 同步读取缓冲
    size_t read_pos_{0};       ///< 当前缓冲读位置
    size_t read_size_{0};      ///< 当前缓冲有效长度

    ssize_t raw_send(const char* data, size_t len);
    ssize_t raw_recv(char* buf, size_t len);
    bool read_char(char& ch);
    ssize_t read_some(char* buf, size_t len);
    bool read_exact(char* buf, size_t len);
    bool read_line(string& out, size_t limit = max_line_length.bytes());
    smtp_response read_response(size_t max_lines = 128);

    void write_all(string_view data);
    void write_line(string_view line);
    void write_response(int code, string_view message);
    void write_multiline_response(int code, const vector<string>& lines);

    void prepare_client_tls(const ssl_context& ctx, const string& sni_hostname);
    void prepare_server_tls(const ssl_context& ctx);
    void connect_tls();
    void accept_tls();
    void reset_tls() noexcept;

#ifdef NEFORCE_STANDARD_20
    task<result<size_t>> async_send_raw(reactor& ctx, memory_view<const char> data, cancellation_slot slot);
    task<result<size_t>> async_recv_raw(reactor& ctx, memory_view<char> buffer, cancellation_slot slot);
    task<result<string>> async_read_line(reactor& ctx, cancellation_slot slot, size_t limit = max_line_length.bytes());
    task<result<smtp_response>> async_read_response(reactor& ctx, cancellation_slot slot);
    task<result<void>> async_send_all(reactor& ctx, string_view data, cancellation_slot slot);
    task<result<byte_vector>> async_read_exact(size_t size, cancellation_slot slot);
    task<result<void>> async_accept_tls(cancellation_slot slot);
#endif

public:
    smtp_socket();
    ~smtp_socket() override;

    smtp_socket(const smtp_socket&) = delete;
    smtp_socket& operator=(const smtp_socket&) = delete;
    smtp_socket(smtp_socket&&) noexcept;
    smtp_socket& operator=(smtp_socket&&) noexcept;

    /**
     * @brief 从原生句柄构造
     * @param fd 原生 socket 句柄
     */
    explicit smtp_socket(native_socket_type fd) noexcept;

    /**
     * @brief 从 TCP socket 转移构造
     * @param sock TCP socket
     */
    explicit smtp_socket(tcp_socket sock);

    /**
     * @brief TLS 是否已激活
     * @return 已激活返回 true
     */
    NEFORCE_NODISCARD bool is_tls_active() const noexcept;

    /**
     * @brief 验证对等方证书
     * @return 验证通过返回 true
     */
    NEFORCE_NODISCARD bool verify_peer() const;

    /**
     * @brief 当前 TLS 密码套件
     * @return 密码套件名称
     */
    NEFORCE_NODISCARD string cipher_name() const;

    /**
     * @brief 当前 TLS 版本
     * @return TLS 版本字符串
     */
    NEFORCE_NODISCARD string tls_version() const;
};


NEFORCE_BEGIN_INNER__
NEFORCE_API bool is_valid_utf8(string_view data) noexcept;
NEFORCE_API bool is_valid_dsn_orcpt(string_view value) noexcept;

NEFORCE_API byte_vector hmac_sha256(const_byte_view key, const_byte_view data);
NEFORCE_API byte_vector pbkdf2_sha256(string_view password, const_byte_view salt, uint32_t iterations);

NEFORCE_API bool constant_time_equal(const_byte_view lhs, const_byte_view rhs) noexcept;

NEFORCE_API string random_nonce(size_t bytes = 18);

NEFORCE_API string saslname_encode(string_view name);
NEFORCE_API string saslname_decode(string_view name);

NEFORCE_API bool scram_attribute(string_view message, string_view key, string& value);
NEFORCE_END_INNER__

/** @} */ // SMTP

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_SOCKET_HPP__
