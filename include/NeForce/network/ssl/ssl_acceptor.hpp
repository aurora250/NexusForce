#ifndef NEFORCE_NETWORK_SSL_SSL_ACCEPTOR_HPP__
#define NEFORCE_NETWORK_SSL_SSL_ACCEPTOR_HPP__

/**
 * @file ssl_acceptor.hpp
 * @brief SSL/TLS Acceptor 实现
 *
 * 此文件提供了 SSL/TLS Acceptor 的实现。
 */

#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/network/ssl/sni_manager.hpp"
#include "NeForce/network/ssl/ssl_socket.hpp"
#include "NeForce/network/tcp/tcp_acceptor.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SSL SSL/TLS
 * @{
 */

/**
 * @class ssl_acceptor
 * @brief SSL/TLS 服务器 Acceptor
 *
 * 使用示例：
 * @code
 * // 创建 SSL 上下文
 * ssl_context ctx(ssl_method::TLS_SERVER);
 * ctx.load_certificate("server.crt", "server.key");
 * ctx.load_verify_locations("ca.crt");
 * ctx.require_client_certificate();  // 可选要求客户端证书
 *
 * // 创建 SSL Acceptor
 * ssl_acceptor acceptor;
 * acceptor.set_ssl_context(move(ctx));
 *
 * // 绑定并监听端口
 * auto endpoint = ip_address::any(ports::https);
 * acceptor.open(endpoint, 128);
 *
 * println("TLS Server listening on ", endpoint);
 *
 * while (true) {
 *     try {
 *         // 接受 TLS 客户端连接
 *         auto client = acceptor.accept_ssl();
 *
 *         // 获取客户端地址
 *         auto client_addr = client.remote_endpoint();
 *         if (client_addr) {
 *             println("New TLS connection from ", client_addr);
 *         }
 *
 *         // 验证客户端证书（如果要求）
 *         if (client.verify_peer()) {
 *             println("Client certificate verified");
 *             println(client.peer_certificate_info());
 *         }
 *
 *         // 处理加密通信
 *         char buffer[1024];
 *         ssize_t received = client.receive({buffer, sizeof(buffer)});
 *         if (received > 0) {
 *             client.send_all({"Hello from TLS server!"});
 *         }
 *     } catch (const exception& e) {
 *         println("Error: ", e.what());
 *     }
 * }
 * @endcode
 *
 * @note 需要先设置有效的 SSL 上下文才能接受连接，SSL 上下文应包含服务器证书和私钥
 */
class NEFORCE_API ssl_acceptor final : public tcp_acceptor {
private:
    ssl_context ctx_;                     ///< 默认 SSL 上下文
    shared_ptr<sni_manager> sni_manager_; ///< 可选的 SNI 证书管理器

    NEFORCE_NODISCARD const ssl_context& select_ssl_context(native_socket_type fd);

public:
    ssl_acceptor();

    /**
     * @brief 设置 SSL 上下文
     * @param ctx SSL 上下文对象
     * @throws ssl_exception 上下文无效时抛出
     */
    void set_ssl_context(ssl_context ctx);

    /**
     * @brief 获取 SSL 上下文引用
     * @return SSL 上下文引用
     */
    NEFORCE_NODISCARD ssl_context& context() noexcept;

    /**
     * @brief 获取 SSL 上下文常量引用
     * @return SSL 上下文常量引用
     */
    NEFORCE_NODISCARD const ssl_context& context() const noexcept;

    /**
     * @brief 设置 SNI 证书管理器
     * @param manager SNI 管理器，传空指针等价于禁用 SNI 选择
     */
    void set_sni_manager(shared_ptr<sni_manager> manager);

    /**
     * @brief 移除 SNI 证书管理器并恢复为固定上下文
     */
    void clear_sni_manager() noexcept;

    /**
     * @brief 是否已设置 SNI 证书管理器
     * @return 已设置返回 true
     */
    NEFORCE_NODISCARD bool has_sni_manager() const noexcept;

    /**
     * @brief 接受 TLS 客户端连接
     * @return 已建立 TLS 连接的 SSL socket
     * @throws socket_exception 接受连接失败时抛出
     * @throws ssl_exception SSL 握手失败时抛出
     * @throws value_exception acceptor 未打开或 SSL 上下文无效时抛出
     */
    NEFORCE_NODISCARD ssl_socket accept_ssl();

    /**
     * @brief 非阻塞接受 TLS 客户端连接
     * @return 有新连接返回已建立 TLS 连接的 SSL socket，无连接返回 none
     * @throws socket_exception 发生错误时抛出
     * @throws ssl_exception SSL 握手失败时抛出
     */
    NEFORCE_NODISCARD optional<ssl_socket> accept_ssl_nonblock();

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步接受 TLS 客户端连接
     * @param slot 取消槽
     * @return 已完成 TLS 握手的 socket 或错误码
     * @note 需要先设置有效的 SSL 上下文
     */
    task<result<ssl_socket>> async_accept(cancellation_slot slot = {});
#endif
};

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_SSL_ACCEPTOR_HPP__
