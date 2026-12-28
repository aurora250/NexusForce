#ifndef NEFORCE_NETWORK_TCP_TCP_SOCKET_HPP__
#define NEFORCE_NETWORK_TCP_TCP_SOCKET_HPP__

/**
 * @file tcp_socket.hpp
 * @brief TCP Socket 实现
 *
 * 此文件提供了 TCP Socket 的实现。
 */

#include "NeForce/core/async/io/stream.hpp"
#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/container/vector.hpp"
#include "NeForce/network/ip_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup TCP TCP
 * @brief TCP 通信相关组件
 * @{
 */

/**
 * @class tcp_socket
 * @brief TCP Socket 类
 *
 * 主要功能：
 * - 连接管理
 * - 数据发送/接收
 * - SSL/TLS
 *
 * 使用示例：
 * @code
 * // TCP 客户端示例
 * tcp_socket client;
 * client.open(AF_INET);
 *
 * auto server = ip_address::parse("192.168.1.100", ports(8080));
 * if (client.connect(*server, milliseconds(3000))) {
 *     string request = "GET / HTTP/1.1\r\nHost: example.com\r\n\r\n";
 *     client.send_all(request.view());
 *
 *     char buffer[4096];
 *     ssize_t received = client.receive({buffer, sizeof(buffer)});
 *     if (received > 0) {
 *         println(string_view(buffer, received));
 *     }
 * }
 *
 * // TCP 服务器示例
 * tcp_socket server;
 * server.open(AF_INET);
 * auto local = ip_address::any(ports(8080));
 * server.bind(local);
 * server.listen(128);
 *
 * auto client_sock = server.accept();  // 接受连接
 * // 与客户端通信...
 * @endcode
 */
class NEFORCE_API tcp_socket : public ip_socket, public stream {
private:
    optional<ssize_t> receive_tcp(memory_view<char> buffer, int flags);

public:
    tcp_socket() = default;
    ~tcp_socket() override = default;

    tcp_socket(tcp_socket&&) = default;
    tcp_socket& operator=(tcp_socket&&) = default;

    /**
     * @brief 从原生句柄构造
     * @param fd 原生 socket 句柄
     */
    explicit tcp_socket(native_socket_type fd) :
    ip_socket(fd) {}

    /**
     * @brief 打开 socket
     * @param f 地址族
     * @throws socket_exception 创建失败时抛出
     */
    void open(ip_family f = ip_family::inet4);

    /**
     * @brief 连接到远程服务器
     * @param endpoint 远程端点地址
     * @param timeout 连接超时时间
     * @param was_blocking 连接前是否处于阻塞模式
     * @return 连接成功返回 true，超时返回 false
     * @throws socket_exception 连接失败时抛出
     * @throws value_exception socket 未打开或端点无效时抛出
     */
    bool connect(const ip_address& endpoint, milliseconds timeout, bool was_blocking = true);

    /**
     * @brief 强制重置并关闭 socket
     *
     * 关闭时丢弃发送缓冲区中尚未发送的数据，并立即向对端发送 RST 段。
     * 适用于需要快速释放资源或主动中止连接的场景。
     */
    void reset_close() noexcept;

    /**
     * @brief 发送数据
     * @param data 要发送的数据
     * @param flags 发送标志
     * @return 实际发送的字节数
     * @throws socket_exception 发送失败时抛出
     * @throws value_exception socket未打开时抛出
     * @note 可能只发送部分数据，需要循环调用直到全部发送完成
     */
    virtual ssize_t send(memory_view<const char> data, int flags = 0);

    /**
     * @brief 带超时的发送数据
     * @param data 要发送的数据
     * @param timeout 发送超时时间
     * @param flags 发送标志
     * @return 实际发送的字节数
     * @throws socket_exception 发送失败或超时时抛出
     */
    ssize_t send(memory_view<const char> data, milliseconds timeout, int flags = 0);

    /**
     * @brief 发送所有数据
     * @param data 要发送的数据
     * @throws socket_exception 发送失败时抛出
     */
    void send_all(memory_view<const char> data);

    /**
     * @brief 接收数据
     * @param buffer 接收缓冲区
     * @param flags 接收标志
     * @return 实际接收的字节数；连接关闭、暂不可读或缓冲区为空时返回 0
     * @throws socket_exception 接收失败时抛出
     * @throws value_exception socket 未打开时抛出
     */
    virtual ssize_t receive(memory_view<char> buffer, int flags = 0);

    /**
     * @brief 接收明文 TCP 数据并区分暂不可读与连接关闭
     * @param buffer 非空接收缓冲区
     * @param flags 接收标志
     * @return 暂不可读时返回空值；其他情况下返回读取字节数，0 表示对端结束发送
     * @throws socket_exception 接收失败时抛出
     * @throws value_exception socket 未打开、使用 TLS 或缓冲区为空时抛出
     */
    optional<ssize_t> receive_with_status(memory_view<char> buffer, int flags = 0);

    /**
     * @brief 接收指定大小的所有数据
     * @param expected_size 期望接收的字节数
     * @return 实际接收的数据
     * @throws socket_exception 接收失败时抛出
     */
    vector<char> receive_all(size_t expected_size);

    /**
     * @brief 检查是否为 SSL/TLS socket
     * @return 始终返回 false
     */
    NEFORCE_NODISCARD virtual bool is_ssl() const noexcept { return false; }

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步连接到远程端点
     * @param endpoint 远程端点地址
     * @param slot 取消槽
     * @return 连接成功返回空，失败返回错误码
     */
    task<result<void>> async_connect(ip_address endpoint, cancellation_slot slot = {});

    /**
     * @brief 异步读取一次
     * @param buffer 接收缓冲区
     * @param slot 取消槽
     * @return 读取字节数或错误，返回 0 表示对端已关闭
     */
    task<result<size_t>> async_read_some(memory_view<char> buffer, cancellation_slot slot = {}) override;

    /**
     * @brief 异步写入一次
     * @param buffer 发送缓冲区
     * @param slot 取消槽
     * @return 写入字节数或错误
     */
    task<result<size_t>> async_write_some(memory_view<const char> buffer, cancellation_slot slot = {}) override;

    /**
     * @brief 尝试非阻塞读取一次
     * @param buffer 接收缓冲区
     * @return 读取字节数，operation_would_block 表示需要等待可读
     */
    result<size_t> try_read_some(memory_view<char> buffer) override;

    /**
     * @brief 尝试非阻塞写入一次
     * @param buffer 发送缓冲区
     * @return 写入字节数，operation_would_block 表示需要等待可写
     */
    result<size_t> try_write_some(memory_view<const char> buffer) override;

    /**
     * @brief 从注册缓冲槽读取
     * @param buffer 注册缓冲区
     * @param slot 取消槽
     * @return 读取字节数或错误码
     */
    task<result<size_t>> read_into(registered_buffer& buffer, cancellation_slot slot = {}) override;

    /**
     * @brief 获取完成模型
     * @return 绑定 reactor 为完成后端时返回 completion，否则返回 readiness
     */
    NEFORCE_NODISCARD io_model model() const noexcept override;
#endif
};


/** @} */ // TCP

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_TCP_TCP_SOCKET_HPP__
