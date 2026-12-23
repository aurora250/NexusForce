#ifndef NEFORCE_NETWORK_TCP_TCP_SERVER_HPP__
#define NEFORCE_NETWORK_TCP_TCP_SERVER_HPP__

/**
 * @file tcp_server.hpp
 * @brief TCP 服务器实现
 *
 * 此文件提供了 TCP 服务器的完整实现，支持普通 TCP 和 SSL/TLS 加密连接。
 */

#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/sync/shared_mutex.hpp"
#include "NeForce/core/system/sysinfo.hpp"
#include "NeForce/network/ssl/ssl_acceptor.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup TCP
 * @{
 */

/**
 * @class tcp_server_base
 * @brief TCP 服务器基类
 *
 * 提供 TCP 服务器的核心功能，包括连接接受、线程池管理、客户端处理和异常处理。
 */
class NEFORCE_API tcp_server_base {
public:
    using client_handler = function<void(unique_ptr<tcp_socket>)>; ///< 客户端处理器类型
    using exception_handler = function<void(const exception&)>;    ///< 异常处理器类型

protected:
    unique_ptr<tcp_acceptor> acceptor_;    ///< TCP 接受器
    reactor& ctx_;                         ///< 异步 I/O 执行上下文
    unique_ptr<reactor::work> ctx_work_;   ///< reactor 工作守卫
    ports port_;                           ///< 监听端口
    atomic<bool> running_{false};          ///< 运行标志
    atomic<bool> accepting_{false};        ///< 是否仍接受新连接
    atomic<size_t> active_connections_{0}; ///< 已接纳且尚未结束处理的连接数
    atomic<size_t> max_connections_{0};    ///< 最大并发连接数，0 表示不限制
    vector<thread> worker_threads_;        ///< 工作线程列表
    size_t worker_count_;                  ///< 工作线程数

    mutable shared_mutex handler_mutex_;

    client_handler client_handler_;       ///< 客户端处理器
    exception_handler exception_handler_; ///< 异常处理器
    mutex acceptor_mutex_;                ///< TCP 接受器互斥锁

    /**
     * @brief 接受连接的主循环
     */
    void accept_loop();

    /**
     * @brief 处理单个客户端连接
     * @param client 已建立连接的 socket
     */
    virtual void handle_client(unique_ptr<tcp_socket> client);

    /**
     * @brief 创建一个客户端连接
     * @return 客户端 socket，无连接返回 none
     */
    virtual optional<unique_ptr<tcp_socket>> accept_one() = 0;

    /**
     * @brief 在工作线程中完成客户端协议准备
     * @param client 已接受的 TCP 客户端
     * @return 成功返回 true
     */
    virtual bool prepare_client(tcp_socket& client);
    virtual size_t pending_handshake_limit() const noexcept { return 0; }

    /**
     * @brief 创建并配置 acceptor
     * @param endpoint 监听地址
     * @param backlog 连接队列大小
     */
    virtual void create_acceptor(const ip_address& endpoint, int backlog) = 0;

public:
    /**
     * @brief 构造函数
     * @param port 监听端口
     * @param ctx 异步 I/O 执行上下文
     * @param worker_count 工作线程数
     */
    explicit tcp_server_base(ports port, reactor& ctx, size_t worker_count = 0);

    /**
     * @brief 析构函数
     *
     * 自动停止服务器。
     */
    virtual ~tcp_server_base();

    tcp_server_base(const tcp_server_base&) = delete;
    tcp_server_base& operator=(const tcp_server_base&) = delete;

    tcp_server_base(tcp_server_base&& other) noexcept = delete;
    tcp_server_base& operator=(tcp_server_base&& other) noexcept = delete;

    /**
     * @brief 设置客户端处理器
     * @param handler 处理器函数
     * @return 设置成功返回 true
     */
    bool set_client_handler(client_handler handler);

    /**
     * @brief 设置异常处理器
     * @param handler 处理器函数
     * @return 设置成功返回 true
     */
    bool set_exception_handler(exception_handler handler);

    /**
     * @brief 启动服务器
     * @param backlog 连接队列大小
     * @return 启动成功返回 true
     */
    virtual bool start(int backlog = socket_base::max_backlog) noexcept;

    /**
     * @brief 停止服务器
     *
     * 等待现有连接处理完成。
     */
    void stop();

    /**
     * @brief 设置最大并发连接数
     * @param limit 上限，0 表示不限制
     */
    void set_max_connections(size_t limit) noexcept;

    /**
     * @brief 获取已接纳且尚未结束处理的连接数
     * @return 连接数
     */
    NEFORCE_NODISCARD size_t active_connection_count() const noexcept;

    /**
     * @brief 停止接受新连接但保持已有连接处理
     */
    void begin_shutdown() noexcept;

    /**
     * @brief 检查服务器是否运行中
     * @return 运行中返回 true
     */
    NEFORCE_NODISCARD bool is_running() const noexcept;

    /**
     * @brief 获取监听端口
     * @return 端口号
     */
    NEFORCE_NODISCARD ports port() const noexcept;
};

/**
 * @class tcp_server
 * @brief TCP服务器类
 *
 * 主要功能：
 * - TCP 服务器启动和停止
 * - SSL/TLS 服务器支持
 * - 线程池处理客户端连接
 * - 非阻塞连接接受
 * - 自定义客户端处理器
 * - 异常处理回调
 */
class NEFORCE_API tcp_server final : public tcp_server_base {
private:
    void create_acceptor(const ip_address& endpoint, int backlog) override;
    optional<unique_ptr<tcp_socket>> accept_one() override;

public:
    using tcp_server_base::tcp_server_base;
};

/** @} */ // TCP

/**
 * @addtogroup SSL SSL/TLS
 * @{
 */

/**
 * @class ssl_server
 * @brief SSL/TLS 服务器类
 *
 * 使用示例：
 * @code
 * // 创建 SSL 服务器
 * ssl_server server(443, 10);
 *
 * // 加载证书
 * if (!server.load_certificate("server.crt", "server.key")) {
 *     println("Failed to load certificate");
 * }
 *
 * // 设置客户端处理器
 * server.set_client_handler([](unique_ptr<tcp_socket> client) {
 *     // client is polymorphic — ssl_socket methods work via virtual dispatch
 *     client->send_all({"response"});
 * });
 *
 * // 启动服务器
 * server.start();
 * @endcode
 */
class NEFORCE_API ssl_server final : public tcp_server_base {
public:
    using handshake_observer = function<void(milliseconds)>; ///< TLS 握手耗时观察器

private:
    ssl_context ssl_ctx_;                     ///< SSL 上下文
    const sni_manager* sni_manager_{nullptr}; ///< 监听器使用的 SNI 证书表
    handshake_observer handshake_observer_;   ///< 握手耗时观察器

private:
    void create_acceptor(const ip_address& endpoint, int backlog) override;
    optional<unique_ptr<tcp_socket>> accept_one() override;
    bool prepare_client(tcp_socket& client) override;
    size_t pending_handshake_limit() const noexcept override { return worker_count_ > 1 ? worker_count_ / 2 : 1; }

public:
    /**
     * @brief 构造函数
     * @param port 监听端口
     * @param ctx 异步 I/O 执行上下文
     * @param worker_count 工作线程数
     */
    explicit ssl_server(ports port, reactor& ctx, size_t worker_count = 0);

    /**
     * @brief 加载证书和私钥
     * @param cert_file 证书文件路径
     * @param key_file 私钥文件路径
     * @return 加载成功返回 true
     */
    bool load_certificate(const path& cert_file, const path& key_file);

    /**
     * @brief 设置 SSL 上下文
     * @param ctx SSL 上下文
     * @throws ssl_exception 服务器运行时或上下文无效时抛出
     */
    void set_ssl_context(ssl_context ctx);

    /**
     * @brief 获取 SSL 上下文
     * @return SSL 上下文引用
     */
    NEFORCE_NODISCARD ssl_context& get_ssl_context() noexcept;

    /**
     * @brief 获取常量SSL上下文
     * @return 常量SSL上下文引用
     */
    NEFORCE_NODISCARD const ssl_context& get_ssl_context() const noexcept;

    /**
     * @brief 设置 TLS 握手耗时观察器
     * @param observer 握手成功后回调耗时，空函数表示关闭
     * @note 观察器在服务器工作线程中调用，必须线程安全
     */
    void set_handshake_observer(handshake_observer observer);

    /**
     * @brief 为 TLS 监听器配置 SNI 证书表。
     * @param manager 在监听器停止之前保持有效的证书表
     * @note 仅可在服务器未运行时调用。
     */
    void set_sni_manager(const sni_manager* manager) noexcept;

    /**
     * @brief 启动SSL服务器
     * @param backlog 连接队列大小
     * @return 启动成功返回true
     *
     * 需要先加载证书或设置SSL上下文。
     */
    bool start(int backlog = socket_base::max_backlog) noexcept override;
};

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_TCP_TCP_SERVER_HPP__
