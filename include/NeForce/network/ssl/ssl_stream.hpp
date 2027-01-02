#ifndef NEFORCE_NETWORK_SSL_SSL_STREAM_HPP__
#define NEFORCE_NETWORK_SSL_SSL_STREAM_HPP__

/**
 * @file ssl_stream.hpp
 * @brief SSL/TLS 流封装
 *
 * 此文件提供了 SSL/TLS 流的封装类，用于在已建立的 TCP 连接上进行 SSL/TLS 加密通信。
 */

#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/async/io/stream.hpp"
#include "NeForce/core/crypto/ocsp.hpp"
#include "NeForce/core/crypto/x509.hpp"
#include "NeForce/core/memory/unique_ptr.hpp"
#include "NeForce/network/ssl/tls/tls_session.hpp"
#include "NeForce/network/ssl/ssl_context.hpp"
#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

class sni_manager;

/**
 * @addtogroup SSL SSL/TLS
 * @{
 */

/**
 * @class ssl_stream
 * @brief SSL/TLS 流封装类
 *
 * 提供加密通信流的接口。
 * 需要先建立 TCP 连接，然后在连接上建立 SSL/TLS 会话。
 *
 * 主要功能：
 * - SSL/TLS 握手
 * - 加密数据读写
 * - 证书验证
 * - SNI 支持
 * - 密码套件和协议版本查询
 * - 非阻塞 I/O 支持
 */
class NEFORCE_API ssl_stream final : public stream {
private:
    shared_ptr<ssl_context::tls_context_config> config_; ///< 原生 TLS 上下文配置
    unique_ptr<ssl_context::tls_connection> connection_; ///< 原生 TLS 连接
    unique_ptr<ssl_context::dtls_interface> dtls_;       ///< 原生 DTLS 连接
    string last_error_;                                  ///< 最后错误信息
    bool is_server_{false};                              ///< 是否为服务端
    bool is_dtls_{false};                                ///< 是否使用 DTLS
    bool is_dtls13_{false};                              ///< 是否使用 DTLS 1.3

public:
    ssl_stream();
    ssl_stream(ssl_stream&& other) noexcept;
    ssl_stream& operator=(ssl_stream&& other) noexcept;

    /**
     * @brief 从 SSL 上下文构造
     * @param ctx SSL 上下文
     * @throws ssl_exception SSL 对象创建失败时抛出
     */
    explicit ssl_stream(const ssl_context& ctx);

    /**
     * @brief 析构函数
     * @note 释放 SSL 对象不会关闭底层文件描述符
     */
    ~ssl_stream() override;

    /**
     * @brief 重置 SSL 流
     * @param ctx SSL 上下文
     * @throws ssl_exception SSL 对象创建失败时抛出
     */
    void reset(const ssl_context& ctx);

    /**
     * @brief 设置底层 socket 文件描述符
     * @param fd socket 文件描述符
     * @throws ssl_exception 设置失败时抛出
     * @throws value_exception 文件描述符无效时抛出
     */
    void set_fd(native_socket_type fd);

    /**
     * @brief 设置 TLS 服务端证书的校验身份，独立于 SNI。
     * @param identity 目标 DNS 名称或 IP 地址
     */
    void set_peer_identity(const string& identity);

    /**
     * @brief 设置 TLS 记录读写的单调时钟截止时间。
     * @param deadline 截止时间，空值表示清除
     * @note 仅在独占流时设置；须配合非阻塞套接字使用。
     */
    void set_io_deadline(optional<steady_clock::time_point> deadline);

    /**
     * @brief 设置可取消的 TLS 记录读写截止时间。
     * @param deadline 截止时间，空值表示不设时限
     * @param running 标志变为 false 时取消读写；在清除前须保持有效
     * @note 仅在独占非阻塞流时使用。
     */
    void set_io_deadline(optional<steady_clock::time_point> deadline, const atomic<bool>* running);

    /**
     * @brief 设置本次服务端握手可用的 SNI 证书表。
     * @param manager 必须在握手期间保持有效的证书表，可空
     * @note 只选择证书和私钥，其他安全策略仍来自监听上下文。
     */
    void set_server_sni(const sni_manager* manager);

    /**
     * @brief 执行服务器端 TLS 握手
     * @throws ssl_exception 握手失败时抛出
     */
    void accept();

    /**
     * @brief 执行客户端 TLS 握手
     * @return 握手成功返回 true
     * @throws ssl_exception 握手失败时抛出
     * @warning TLS 1.3 客户端握手成功可能先于服务器验证客户端证书并拒绝，mTLS 调用方必须继续读写观察服务器告警/关闭
     */
    bool connect();

    /**
     * @brief 关闭 SSL 连接
     * @note 释放 SSL 对象不会关闭底层文件描述符
     */
    void close() noexcept;

    /**
     * @brief 优雅关闭 TLS，交换 close_notify 后释放 SSL 对象
     * @note 可能阻塞等待对端 close_notify
     */
    void shutdown() noexcept;

    /**
     * @brief 读取加密数据
     * @param buffer 接收缓冲区
     * @param size 要读取的字节数
     * @return 实际读取的字节数，-1 表示错误，0 表示需要重试（非阻塞模式）
     */
    ssize_t read(void* buffer, size_t size);

    /**
     * @brief 写入加密数据
     * @param buffer 要发送的数据
     * @param size 数据大小
     * @return 实际写入的字节数，-1 表示错误，0 表示需要重试（非阻塞模式）
     */
    ssize_t write(const void* buffer, size_t size);

    /**
     * @brief 读取所有可用数据
     * @param max_size 最大读取字节数
     * @return 读取的数据
     * @throws ssl_exception 读取失败时抛出
     */
    vector<char> read_all(size_t max_size = 8192);

    /**
     * @brief 写入所有数据
     * @param data 要发送的数据
     * @param size 数据大小
     * @return 成功返回 true
     */
    bool write_all(const void* data, size_t size);

    /**
     * @brief 获取缓冲区中可读字节数
     * @return 内部缓冲区中已解密但未读取的字节数
     */
    NEFORCE_NODISCARD int pending() const;

    /**
     * @brief 设置 SNI 主机名
     * @param hostname 服务器主机名
     * @throws ssl_exception 设置失败时抛出
     * @throws value_exception 主机名为空时抛出
     */
    void set_sni_hostname(const string& hostname);

    /**
     * @brief 获取对等方证书
     * @return X509 证书
     */
    NEFORCE_NODISCARD x509_cert peer_certificate() const;

    /**
     * @brief 验证对等方证书有效性
     * @return 验证通过返回 true
     */
    NEFORCE_NODISCARD bool verify_peer() const;

    /**
     * @brief 获取对等方提供的 OCSP stapling 响应
     * @return 按证书链索引排列的 OCSP 响应，未收到返回空，缺失响应的链位置为无效响应
     * @note 仅 TLS 1.2/1.3 支持
     */
    NEFORCE_NODISCARD vector<ocsp_response> peer_ocsp_responses() const;

    /**
     * @brief 获取密码套件名称
     * @return 密码套件名称
     */
    NEFORCE_NODISCARD string cipher_name() const;

    /**
     * @brief 获取TLS协议版本
     * @return 协议版本字符串
     */
    NEFORCE_NODISCARD string version() const;

    /**
     * @brief 获取协商的 TLS 协议版本
     * @return 握手后返回协商版本，握手前返回上下文的最大版本
     */
    NEFORCE_NODISCARD tls_version protocol_version() const;

    /**
     * @brief 获取当前 TLS 会话
     * @return 会话共享指针，无会话返回空
     */
    NEFORCE_NODISCARD shared_ptr<tls_session> session() const;

    /**
     * @brief 设置待恢复的 TLS 会话
     * @param session 会话
     *
     * 当对端证书校验身份、校验深度、OCSP/吊销策略或信任库与建链时不一致时，客户端将不恢复该会话并自动回退到完整握手。
     * mTLS 会话会比较当前配置的客户端证书与会话绑定的客户端证书指纹，变化时客户端不提供 PSK 并回退完整握手。
     * 服务端在接受 PSK 前重新校验缓存的客户端证书链和当前策略，不满足时拒绝 PSK 并回退完整握手。
     * 若已接受 PSK 后才发现客户端出示了不同证书，协议无法在同一连接内回退，服务端必须按 fail-closed 断开，客户端应清除该会话后重新发起完整握手。
     */
    void set_session(shared_ptr<tls_session> session);

    /**
     * @brief 非阻塞收取 TLS 1.3 会话票据
     * @note 不读取应用数据；接收到的应用数据会保留在内部缓冲区
     */
    void poll_session_tickets();

    /**
     * @brief 获取 ALPN 协商的协议名称
     * @return TLS 握手期间通过 ALPN 协商确定的应用层协议名称字符串，未协商返回空
     */
    NEFORCE_NODISCARD string alpn_negotiated() const;

    /**
     * @brief 导出 TLS 密钥材料
     * @param label 导出标签，RFC 8446 直接使用，RFC 5705 由实现添加 EXPORTER- 前缀
     * @param context 上下文数据
     * @param length 导出长度，不能超过当前套件哈希长度乘以 255
     * @return 导出的密钥材料
     * @throws value_exception 标签、上下文或长度非法时抛出
     * @throws ssl_exception 握手未完成、流未初始化、DTLS 不支持或导出状态不可用时抛出
     */
    NEFORCE_NODISCARD byte_vector export_keying_material(string_view label, const_byte_view context,
                                                         size_t length) const;

    /**
     * @brief 获取最后错误信息
     * @return 错误描述字符串
     */
    NEFORCE_NODISCARD const string& last_error() const;

    /**
     * @brief 检查SSL对象是否有效
     * @return 有效返回true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 布尔转换运算符
     * @return 有效返回true
     */
    explicit operator bool() const noexcept;

    /**
     * @brief 检查流是否使用 DTLS
     * @return 使用 DTLS 返回 true
     * @note DTLS 流使用已连接的 UDP socket，记录层与握手语义由 DTLS 1.2 实现
     */
    NEFORCE_NODISCARD bool is_dtls() const noexcept;

    /**
     * @brief 检查流是否使用 DTLS 1.3
     * @return 使用 DTLS 1.3 返回 true
     */
    NEFORCE_NODISCARD bool is_dtls13() const noexcept;

    /**
     * @brief 在 DTLS 1.3 握手完成前发送 0-RTT early data
     * @param buffer 数据缓冲区
     * @param size 数据大小
     * @return 已接受发送返回 true
     *
     * 仅当客户端 SSL 上下文通过 enable_early_data() 明确授权应用 profile 后可用，
     * 服务端必须启用 0-RTT，否则客户端会回退到 1-RTT 握。
     * 
     * 调用方必须保证数据幂等，并在握手完成后通过 early_data_accepted() 检查是否被接受，未被接受时应在握手完成后重新发送数据。
     */
    bool write_early_data(const void* buffer, size_t size);

    /**
     * @brief 查询 DTLS 1.3 服务端是否接受了 0-RTT early data
     * @return 接受返回 true
     */
    NEFORCE_NODISCARD bool early_data_accepted() const noexcept;

    /**
     * @brief 获取原生 SSL 对象指针
     * @return SSL 指针
     */
    NEFORCE_NODISCARD void* native_handle() const noexcept;

    /**
     * @brief 当前连接是否复用了已有会话
     * @return 复用了会话返回 true
     */
    NEFORCE_NODISCARD bool session_reused() const noexcept;

    /**
     * @brief 当前会话是否可复用
     * @return 可复用返回 true
     */
    NEFORCE_NODISCARD bool session_resumable() const noexcept;

    /**
     * @brief 释放 SSL 对象所有权
     * @return SSL 指针
     */
    NEFORCE_NODISCARD void* release() noexcept;

    /**
     * @brief 销毁由 release() 转移所有权的连接对象
     * @param handle release() 返回的句柄，可为空
     */
    void destroy_released(void* handle) noexcept;

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步 TLS 握手
     * @param slot 取消槽
     * @return 握手成功返回空，失败返回错误码
     * @warning TLS 1.3 客户端握手成功可能先于服务器验证客户端证书并拒绝，mTLS 调用方必须继续读写观察服务器告警/关闭
     */
    task<result<void>> async_handshake(cancellation_slot slot = {});

    /**
     * @brief 异步 SSL 读取
     * @param buffer 接收缓冲区
     * @param slot 取消槽
     * @return 读取字节数或错误码，返回 0 表示对端已关闭
     */
    task<result<size_t>> async_read_some(memory_view<char> buffer, cancellation_slot slot = {}) override;

    /**
     * @brief 异步 SSL 写入
     * @param buffer 发送缓冲区
     * @param slot 取消槽
     * @return 写入字节数或错误码
     */
    task<result<size_t>> async_write_some(memory_view<const char> buffer, cancellation_slot slot = {}) override;
#endif
};

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_SSL_STREAM_HPP__
