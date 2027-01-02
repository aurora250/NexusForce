#ifndef NEFORCE_NETWORK_SSL_SSL_SOCKET_HPP__
#define NEFORCE_NETWORK_SSL_SSL_SOCKET_HPP__

/**
 * @file ssl_socket.hpp
 * @brief SSL/TLS 安全 Socket 实现
 *
 * 此文件提供了 SSL/TLS 安全 Socket 的实现。
 */

#include "NeForce/network/tcp/tcp_socket.hpp"
#include "NeForce/network/ssl/ssl_exception.hpp"
#include "NeForce/network/ssl/ssl_stream.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SSL SSL/TLS
 * @{
 */

/**
 * @class ssl_socket
 * @brief SSL/TLS 安全 Socket 类
 *
 * 主要功能：
 * - SSL/TLS 客户端初始化
 * - SSL/TLS 服务器端初始化
 * - 加密数据发送和接收
 * - 对等方证书信息获取
 * - 无缝透明替换 TCP socket
 *
 * 使用示例：
 * @code
 * ssl_context ctx(ssl_method::TLS_CLIENT);
 * ctx.load_verify_locations("ca-bundle.crt");
 *
 * ssl_socket client;
 * client.open(AF_INET);
 *
 * auto server = ip_address::parse("example.com", ports::https);
 * client.connect(*server, milliseconds(3000));
 * client.init_client_ssl(ctx, "example.com");
 *
 * // 发送 HTTPS 请求
 * string request = "GET / HTTP/1.1\r\nHost: example.com\r\n\r\n";
 * client.send_all(request.view());
 *
 * // 接收响应
 * char buffer[4096];
 * ssize_t received = client.receive({buffer, sizeof(buffer)});
 * if (received > 0) {
 *     println(string_view(buffer, received));
 * }
 *
 * // 获取证书信息
 * println(client.peer_certificate_info());
 *
 * // SSL 服务器示例
 * ssl_context server_ctx(ssl_method::TLS_SERVER);
 * server_ctx.load_certificate("server.crt", "server.key");
 *
 * ssl_acceptor acceptor;
 * acceptor.open(ip_address::any(ports::https));
 *
 * auto client_sock = acceptor.accept_ssl();
 * client_sock.set_ssl_context(server_ctx);
 *
 * // 与客户端进行加密通信
 * @endcode
 */
class NEFORCE_API ssl_socket final : public tcp_socket {
private:
    optional<ssl_stream> ssl_; ///< SSL 流对象

public:
    ssl_socket();
    ~ssl_socket() override;

    ssl_socket(ssl_socket&& other) noexcept;
    ssl_socket& operator=(ssl_socket&& other) noexcept;

    /**
     * @brief 从原生句柄构造
     * @param fd 原生 socket 句柄
     */
    explicit ssl_socket(native_socket_type fd);

    /**
     * @brief 从 TCP socket 转移构造
     * @param sock TCP socket 对象
     */
    explicit ssl_socket(tcp_socket sock);

    /**
     * @brief 初始化服务器端 SSL
     * @param ctx 已加载 CA 证书的 SSL 上下文
     * @throws ssl_exception SSL 握手失败时抛出
     * @throws value_exception socket 未打开时抛出
     */
    void init_server_ssl(const ssl_context& ctx);

    /**
     * @brief 在指定时限内完成服务端 TLS 握手。
     * @param ctx 监听上下文
     * @param timeout 握手时限
     * @param sni 可选的证书表
     * @param running 可选的监听器运行标志，清除时取消握手
     * @throws ssl_exception 握手失败或超时
     */
    void init_server_ssl(const ssl_context& ctx, milliseconds timeout, const sni_manager* sni = nullptr,
                         const atomic<bool>* running = nullptr);

    /**
     * @brief 初始化客户端端 SSL
     * @param ctx 已加载 CA 证书的 SSL 上下文
     * @param hostname 服务器主机名
     * @param session 可复用会话
     * @throws ssl_exception SSL 握手失败时抛出
     * @throws value_exception socket 未打开时抛出
     * @warning TLS 1.3 客户端握手成功可能先于服务器验证客户端证书并拒绝，mTLS 调用方必须继续读写观察服务器告警/关闭
     */
    void init_client_ssl(const ssl_context& ctx, const string& hostname = "",
                         shared_ptr<tls_session> session = nullptr);

    /**
     * @brief 在指定时限内完成客户端 TLS 握手。
     * @param ctx TLS 策略、凭据及信任库
     * @param hostname 校验目标证书所用的 DNS 名称或 IP
     * @param session 可选会话，必须属于同一身份和策略
     * @param timeout 握手时限
     * @param sni_override 可选 SNI 覆盖，不改变证书校验身份
     * @throws ssl_exception 握手失败或超时，连接将被关闭
     * @warning TLS 1.3 客户端握手成功可能先于服务器验证客户端证书并拒绝，mTLS 调用方必须继续读写观察服务器告警/关闭
     */
    void init_client_ssl(const ssl_context& ctx, const string& hostname, shared_ptr<tls_session> session,
                         milliseconds timeout, const string& sni_override = {});

    /**
     * @brief 准备服务器端 SSL
     * @param ctx 已加载 CA 证书的 SSL 上下文
     * @throws ssl_exception SSL 对象创建失败时抛出
     * @throws value_exception socket 未打开时抛出
     */
    void prepare_server_ssl(const ssl_context& ctx);

    /**
     * @brief 准备客户端端 SSL
     * @param ctx 已加载 CA 证书的 SSL 上下文
     * @param hostname 服务器主机名
     * @throws ssl_exception SSL 对象创建失败时抛出
     * @throws value_exception socket 未打开时抛出
     * @note 将 SSL 置于连接状态，不执行握手
     */
    void prepare_client_ssl(const ssl_context& ctx, const string& hostname = "");

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步执行 SSL/TLS 握手
     * @param slot 取消槽
     * @return 握手成功返回空，失败返回错误码
     * @note 需要先完成 SSL 准备
     */
    task<result<void>> async_handshake(cancellation_slot slot = {});

    /**
     * @brief 异步读取一次
     * @param buffer 接收缓冲区
     * @param slot 取消槽
     * @return 读取字节数或错误码
     */
    task<result<size_t>> async_read_some(memory_view<char> buffer, cancellation_slot slot = {}) override;

    /**
     * @brief 异步写入一次
     * @param buffer 发送缓冲区
     * @param slot 取消槽
     * @return 写入字节数或错误码
     */
    task<result<size_t>> async_write_some(memory_view<const char> buffer, cancellation_slot slot = {}) override;

    /**
     * @brief 尝试非阻塞读取一次
     * @param buffer 接收缓冲区
     * @return SSL 层不提供绕过解密的尝试读取，返回 operation_not_supported
     */
    result<size_t> try_read_some(memory_view<char> buffer) override;

    /**
     * @brief 尝试非阻塞写入一次
     * @param buffer 发送缓冲区
     * @return SSL 层不提供绕过加密的尝试写入，返回 operation_not_supported
     */
    result<size_t> try_write_some(memory_view<const char> buffer) override;

    /**
     * @brief 获取完成模型
     * @return SSL 数据走就绪模型，始终返回 readiness
     */
    NEFORCE_NODISCARD io_model model() const noexcept override;

    /**
     * @brief 从注册缓冲槽读取解密数据
     * @param buffer 注册缓冲区
     * @param slot 取消槽
     * @return 读取字节数或错误码
     */
    task<result<size_t>> read_into(registered_buffer& buffer, cancellation_slot slot = {}) override;
#endif

    /**
     * @brief 获取对等方证书信息
     * @return 证书信息字符串
     */
    NEFORCE_NODISCARD string peer_certificate_info() const;

    /**
     * @brief 获取当前 TLS 连接收到的 OCSP stapling 响应
     * @return 按证书链索引排列的 OCSP 响应，未握手、未收到或 DTLS 返回空
     */
    NEFORCE_NODISCARD vector<ocsp_response> peer_ocsp_responses() const;

    /**
     * @brief 获取 ALPN 协商的协议名称
     * @return 协议名称字符串
     */
    NEFORCE_NODISCARD string get_alpn_negotiated() const;

    /**
     * @brief 导出当前 TLS 会话的密钥材料
     * @param label 导出标签
     * @param context 上下文数据
     * @param length 导出长度，不能超过当前套件哈希长度乘以 255
     * @return 导出的密钥材料
     * @throws value_exception 标签、上下文或长度非法时抛出
     * @throws ssl_exception SSL 未初始化、握手未完成、DTLS 不支持或导出状态不可用时抛出
     */
    NEFORCE_NODISCARD byte_vector export_keying_material(string_view label, const_byte_view context,
                                                         size_t length) const;

    /**
     * @brief 发送加密数据
     * @param data 要发送的数据
     * @param flags 发送标志
     * @return 实际发送的字节数
     * @throws ssl_exception 发送失败时抛出
     */
    ssize_t send(memory_view<const char> data, int flags = 0) override;

    /**
     * @brief 接收解密数据
     * @param buffer 接收缓冲区
     * @param flags 接收标志
     * @return 实际接收的字节数
     * @throws ssl_exception 接收失败时抛出
     */
    ssize_t receive(memory_view<char> buffer, int flags = 0) override;

    /**
     * @brief 关闭 SSL 连接和底层 socket
     */
    bool close() noexcept override;

    /**
     * @brief 检查是否处于 SSL/TLS 状态
     * @return SSL/TLS 是否激活
     */
    NEFORCE_NODISCARD bool is_ssl() const noexcept override;

    /**
     * @brief 检查 SSL 通道是否使用 DTLS
     * @return 使用 DTLS 返回 true
     * @note DTLS 通道必须运行在已连接的 UDP socket 上
     */
    NEFORCE_NODISCARD bool is_dtls() const noexcept;

    /**
     * @brief 是否暂时无数据
     * @return 需要等待更多 TLS 数据返回 true
     */
    NEFORCE_NODISCARD bool read_would_block() const noexcept;

    /**
     * @brief 当前连接是否复用 TLS 会话
     * @return 复用返回 true
     */
    NEFORCE_NODISCARD bool session_reused() const noexcept;

    /**
     * @brief 处理握手后的会话票据消息
     *
     * 短暂切换为非阻塞读取一个字节处理 TLS 1.3 NewSessionTicket。
     */
    void drain_session_tickets();

    /**
     * @brief 获取 SSL 流对象的引用
     * @return SSL 流引用
     * @throws ssl_exception SSL 未初始化时抛出
     */
    NEFORCE_NODISCARD ssl_stream& get_ssl_stream();

    /**
     * @brief 获取 SSL 流对象的常量引用
     * @return SSL 流常量引用
     * @throws ssl_exception SSL 未初始化时抛出
     */
    NEFORCE_NODISCARD const ssl_stream& get_ssl_stream() const;
};

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_SSL_SOCKET_HPP__
