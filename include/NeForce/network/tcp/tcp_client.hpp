#ifndef NEFORCE_NETWORK_TCP_TCP_CLIENT_HPP__
#define NEFORCE_NETWORK_TCP_TCP_CLIENT_HPP__

/**
 * @file tcp_client.hpp
 * @brief TCP客户端实现
 *
 * 此文件提供了TCP客户端的完整实现，支持普通TCP和SSL/TLS加密连接。
 * 支持DNS解析、自动重连、超时控制、SSL证书验证等功能。
 *
 * 主要功能：
 * - TCP/SSL客户端连接
 * - DNS解析
 * - 自动重连机制
 * - 超时控制
 * - SSL/TLS支持
 * - 数据发送接收
 * - 连接状态回调
 */

#include "NeForce/network/dns/dns_resolver.hpp"
#include "NeForce/network/ssl/ssl_session_cache.hpp"
#include "NeForce/network/ssl/ssl_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup TCP
 * @{
 */

/**
 * @class tcp_client_base
 * @brief TCP 客户端基类
 *
 * 提供 TCP 客户端的核心功能，
 * 包括连接管理、DNS解析、数据收发和自动重连。派生类实现具体的 socket 创建。
 */
class NEFORCE_API tcp_client_base {
public:
    using exception_handler = function<void(const exception&)>;    ///< 异常处理器类型
    using connect_callback = function<void(const string&, ports)>; ///< 连接回调类型
    using disconnect_callback = function<void()>;                  ///< 断开回调类型

protected:
    mutable unique_ptr<dns::dns_resolver> dns_; ///< DNS 解析客户端
    reactor* dns_ctx_{nullptr};                 ///< DNS 客户端使用的执行上下文
    dns::dns_resolver::config dns_config_;      ///< 自定义 DNS 配置
    bool dns_use_tcp_{false};                   ///< DNS 是否使用 TCP
    unique_ptr<tcp_socket> socket_;             ///< TCP socket

    string connected_host_;                    ///< 已连接的主机名
    ports connected_port_;                     ///< 已连接的端口
    int reconnect_attempts_ = 3;               ///< 最大重连次数
    atomic<int> current_reconnect_attempt_{0}; ///< 当前重连次数

    milliseconds connect_timeout_{5000}; ///< 连接超时
    milliseconds send_timeout_{5000};    ///< 发送超时
    milliseconds recv_timeout_{5000};    ///< 接收超时
    milliseconds reconnect_delay_{1000}; ///< 重连延迟

    bool auto_reconnect_ = false;         ///< 是否自动重连
    bool prefer_ipv6_ = false;            ///< 是否优先IPv6
    atomic<bool> is_reconnecting_{false}; ///< 是否正在重连

    connect_callback connect_callback_;       ///< 连接成功回调
    disconnect_callback disconnect_callback_; ///< 断开连接回调
    exception_handler exception_handler_;     ///< 异常处理器

    /**
     * @brief 创建新的socket对象
     * @return socket智能指针
     */
    virtual unique_ptr<tcp_socket> create_socket() = 0;

    /**
     * @brief 连接建立后的额外处理
     * @return 处理成功返回true
     */
    virtual bool post_connect() { return true; }

    /**
     * @brief 连接断开前的清理工作
     */
    virtual void pre_disconnect() {}

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步连接建立后的额外处理
     * @param sock 已建立 TCP 连接的 socket 指针
     * @return 处理成功返回空，失败返回错误码
     */
    virtual task<result<void>> async_post_connect(tcp_socket* sock) { co_return result<void>{}; }
#endif

    /**
     * @brief 尝试连接到指定IP
     * @param ip IP地址
     * @param port 端口
     * @return 是否连接成功
     */
    bool try_connect_to_ip(const string& ip, ports port);

    /**
     * @brief 按需创建 DNS 客户端
     */
    void ensure_dns() const;

    /**
     * @brief 需要时执行重连
     * @return 是否重连成功
     */
    bool reconnect_if_needed();

    /**
     * @brief 处理异常
     * @param e 异常对象
     */
    void handle_exception(const exception& e) const;

    /**
     * @brief 关闭 socket 并清理连接状态
     */
    void close_connection() noexcept;

public:
    /**
     * @brief 构造函数
     * @param ctx 异步 I/O 执行上下文
     */
    explicit tcp_client_base(reactor& ctx);

    /**
     * @brief 构造函数（带DNS客户端）
     * @param cfg DNS配置
     * @param ctx 异步 I/O 执行上下文
     * @param use_tcp DNS是否使用TCP
     */
    explicit tcp_client_base(dns::dns_resolver::config cfg, reactor& ctx, bool use_tcp = false);

    /**
     * @brief 析构函数
     */
    virtual ~tcp_client_base();

    tcp_client_base(const tcp_client_base&) = delete;
    tcp_client_base& operator=(const tcp_client_base&) = delete;
    tcp_client_base(tcp_client_base&&) noexcept = default;
    tcp_client_base& operator=(tcp_client_base&&) noexcept = default;

    /**
     * @brief 设置连接超时时间
     * @param timeout 超时时间
     * @throws value_exception timeout 为 0 或负数时抛出
     */
    void set_connect_timeout(milliseconds timeout);

    /**
     * @brief 获取连接超时时间
     * @return 超时时间
     */
    NEFORCE_NODISCARD milliseconds connect_timeout() const noexcept;

    /**
     * @brief 设置发送超时时间
     * @param timeout 超时时间
     * @throws value_exception timeout 为 0 或负数时抛出
     */
    void set_send_timeout(milliseconds timeout);

    /**
     * @brief 获取发送超时时间
     * @return 超时时间
     */
    NEFORCE_NODISCARD milliseconds send_timeout() const noexcept;

    /**
     * @brief 设置接收超时时间
     * @param timeout 超时时间
     * @throws value_exception timeout 为 0 或负数时抛出
     */
    void set_recv_timeout(milliseconds timeout);

    /**
     * @brief 获取接收超时时间
     * @return 超时时间
     */
    NEFORCE_NODISCARD milliseconds recv_timeout() const noexcept;

    /**
     * @brief 设置自动重连
     * @param enable 是否启用
     * @param max_attempts 最大重连次数
     * @throws value_exception max_attempts 为 0 或负数时抛出
     */
    void set_auto_reconnect(bool enable, int max_attempts = 3);

    /**
     * @brief 检查是否启用自动重连
     * @return 启用返回true
     */
    NEFORCE_NODISCARD bool is_auto_reconnect() const noexcept;

    /**
     * @brief 获取最大重连次数
     * @return 重连次数
     */
    NEFORCE_NODISCARD int reconnect_attempts() const noexcept;

    /**
     * @brief 获取当前重连尝试次数
     * @return 当前次数
     */
    NEFORCE_NODISCARD int current_reconnect_attempt() const noexcept;

    /**
     * @brief 设置重连延迟时间
     * @param delay 延迟时间
     * @throws value_exception delay为负数时抛出
     */
    void set_reconnect_delay(milliseconds delay);

    /**
     * @brief 获取重连延迟时间
     * @return 延迟时间
     */
    NEFORCE_NODISCARD milliseconds reconnect_delay() const noexcept;

    /**
     * @brief 设置是否优先使用IPv6
     * @param prefer 是否优先
     */
    void set_prefer_ipv6(bool prefer) noexcept;

    /**
     * @brief 检查是否优先使用IPv6
     * @return 优先返回true
     */
    NEFORCE_NODISCARD bool prefer_ipv6() const noexcept;

    /**
     * @brief 设置DNS服务器配置
     * @param cfg DNS配置
     */
    void set_dns_server(dns::dns_resolver::config cfg);

    /**
     * @brief 设置异常处理器
     * @param handler 处理函数
     */
    void set_exception_handler(exception_handler handler);

    /**
     * @brief 设置连接成功回调
     * @param callback 回调函数
     */
    void set_connect_callback(connect_callback callback);

    /**
     * @brief 设置断开连接回调
     * @param callback 回调函数
     */
    void set_disconnect_callback(disconnect_callback callback);

    /**
     * @brief 连接到服务器
     * @param host 主机名或 IP 地址
     * @param port 端口
     * @return 连接成功返回 true
     * @note 支持域名解析，自动尝试所有解析到的 IP 地址
     */
    virtual bool connect(const string& host, ports port);

    /**
     * @brief 断开连接
     */
    void disconnect() noexcept;

    /**
     * @brief 发送数据
     * @param data 数据指针
     * @param length 数据长度
     * @return 实际发送字节数，失败返回 -1
     */
    ssize_t send(const void* data, size_t length);

    /**
     * @brief 发送字符串数据
     * @param data 字符串视图
     * @return 实际发送字节数，失败返回 -1
     */
    ssize_t send(string_view data) { return send(data.data(), data.size()); }

    /**
     * @brief 发送所有数据
     * @param data 数据指针
     * @param length 数据长度
     * @return 发送成功返回 true
     */
    bool send_all(const void* data, size_t length);

    /**
     * @brief 发送所有字符串数据
     * @param data 字符串视图
     * @return 发送成功返回 true
     */
    bool send_all(string_view data);

    /**
     * @brief 接收数据
     * @param buffer 接收缓冲区
     * @param length 缓冲区大小
     * @return 实际接收字节数，0 表示连接关闭，-1 表示错误
     */
    ssize_t receive(void* buffer, size_t length);

    /**
     * @brief 接收所有可用数据
     * @param max_size 最大接收字节，0 表示无限制
     * @return 接收到的数据
     */
    vector<char> receive_all(size_t max_size = 0);

    /**
     * @brief 接收指定大小的数据
     * @param buffer 接收缓冲区
     * @return 接收成功返回 true
     */
    bool receive_exact(memory_view<char> buffer);

    /**
     * @brief 接收一行数据
     * @param max_length 最大行长度
     * @return 行字符串，失败返回 none
     */
    optional<string> receive_line(size_t max_length = 8192);

    /**
     * @brief 检查是否已连接
     * @return 已连接返回 true
     */
    NEFORCE_NODISCARD bool is_connected() const noexcept;

    /**
     * @brief 将已连接的普通 TCP socket 升级为 TLS
     * @param ctx 客户端 SSL 上下文
     * @param hostname 目标主机名
     * @param verify_peer 是否校验证书
     * @return 升级并握手成功返回 true
     * @note 失败时连接已不可用，调用方应断开并重建
     */
    bool upgrade_to_ssl(ssl_context ctx, const string& hostname, bool verify_peer = true);

    /**
     * @brief 在已建立的明文隧道中对目标源站发起 TLS 握手。
     * @param ctx 源站 TLS 上下文，保留其校验策略、信任库和客户端凭据
     * @param origin_host 源站的 DNS 名称或 IP 地址，不得使用代理地址
     * @return 握手成功返回 true；失败关闭隧道
     */
    bool upgrade_to_ssl_for_origin(ssl_context ctx, const string& origin_host);

    /**
     * @brief 检查是否正在重连
     * @return 正在重连返回true
     */
    NEFORCE_NODISCARD bool is_reconnecting() const noexcept;

    /**
     * @brief 获取当前连接的主机名
     * @return 主机名
     */
    NEFORCE_NODISCARD const string& connected_host() const noexcept;

    /**
     * @brief 获取当前连接的端口
     * @return 端口
     */
    NEFORCE_NODISCARD ports connected_port() const noexcept;

    /**
     * @brief 获取底层 socket 引用
     * @return socket 引用
     * @throws value_exception 未连接时抛出
     */
    NEFORCE_NODISCARD tcp_socket& socket();

    /**
     * @brief 获取底层 socket 常量引用
     * @return socket 常量引用
     * @throws value_exception 未连接时抛出
     */
    NEFORCE_NODISCARD const tcp_socket& socket() const;

    /**
     * @brief 获取 DNS 客户端
     * @return DNS 客户端引用
     */
    NEFORCE_NODISCARD dns::dns_resolver& get_dns_resolver();

    /**
     * @brief 获取 DNS 客户端常量引用
     * @return DNS 客户端常量引用
     */
    NEFORCE_NODISCARD const dns::dns_resolver& get_dns_resolver() const;

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步连接
     * @param endpoint 远程端点地址
     * @param slot 取消槽
     * @return 连接成功返回空，失败返回错误码
     */
    virtual task<result<void>> async_connect(ip_address endpoint, cancellation_slot slot = {});

    /**
     * @brief 异步读取一次
     * @param buffer 接收缓冲区
     * @param slot 取消槽
     * @return 读取字节数或错误码
     */
    task<result<size_t>> async_read_some(memory_view<char> buffer, cancellation_slot slot = {});

    /**
     * @brief 异步写入一次
     * @param buffer 发送缓冲区
     * @param slot 取消槽
     * @return 写入字节数或错误码
     */
    task<result<size_t>> async_write_some(memory_view<const char> buffer, cancellation_slot slot = {});
#endif
};

/**
 * @class tcp_client
 * @brief TCP客户端类
 *
 * 普通TCP客户端实现，不加密。
 */
class NEFORCE_API tcp_client final : public tcp_client_base {
public:
    using tcp_client_base::tcp_client_base;

protected:
    unique_ptr<tcp_socket> create_socket() override;
};

/** @} */ // TCP

/**
 * @addtogroup SSL SSL/TLS
 * @{
 */

/**
 * @class ssl_client
 * @brief SSL/TLS 客户端类
 *
 * 实现 SSL/TLS 加密的 TCP 客户端，支持证书验证和 SNI。
 *
 * 使用示例：
 * @code
 * // 创建 SSL 客户端
 * ssl_client client;
 *
 * // 加载 CA 证书（可选）
 * client.load_ca_file("ca-bundle.crt");
 *
 * // 设置 SNI 主机名
 * client.set_sni_hostname("example.com");
 *
 * // 设置验证模式
 * client.set_verify_peer(true);
 *
 * // 连接 HTTPS 服务器
 * if (client.connect("example.com", 443)) {
 *     // 发送 HTTPS 请求
 *     client.send_all("GET / HTTP/1.1\r\nHost: example.com\r\n\r\n");
 *
 *     // 获取证书信息
 *     println("Cipher: ", client.cipher_name());
 *     println("Protocol: ", client.protocol_version());
 * }
 * @endcode
 */
class NEFORCE_API ssl_client final : public tcp_client_base {
private:
    optional<ssl_context> ssl_ctx_;               ///< SSL 上下文
    string sni_hostname_;                         ///< SNI 主机名
    bool verify_peer_ = true;                     ///< 是否验证对等方证书
    bool ssl_initialized_ = false;                ///< SSL 是否已初始化
    shared_ptr<ssl_session_cache> session_cache_; ///< 跨连接 TLS 会话缓存

protected:
    unique_ptr<tcp_socket> create_socket() override;
    bool post_connect() override;
    void pre_disconnect() override;
    void cache_session();
#ifdef NEFORCE_STANDARD_20
    task<result<void>> async_post_connect(tcp_socket* sock) override;
#endif

public:
    /**
     * @brief 构造函数
     * @param ioc 异步 I/O 执行上下文
     */
    explicit ssl_client(reactor& ioc) :
    tcp_client_base(ioc) {}

    /**
     * @brief 构造函数
     * @param ioc 异步 I/O 执行上下文
     * @param ctx SSL 上下文
     */
    explicit ssl_client(reactor& ioc, ssl_context ctx);

    ~ssl_client() override { cache_session(); }

    /**
     * @brief 设置 SSL 上下文
     * @param ctx SSL 上下文
     * @throws ssl_exception 已连接或上下文无效时抛出
     */
    void set_ssl_context(ssl_context ctx);

    /**
     * @brief 清除 SSL 上下文，使客户端回到明文 TCP 模式
     * @throws ssl_exception 已连接时抛出
     */
    void clear_ssl_context();

    /**
     * @brief 设置是否验证对等方证书
     * @param verify 是否验证
     * @throws ssl_exception 已连接时抛出
     */
    void set_verify_peer(bool verify);

    /**
     * @brief 获取是否验证对等方证书
     * @return 是否验证对等方证书
     */
    NEFORCE_NODISCARD bool get_verify_peer() const noexcept;

    /**
     * @brief 设置 SNI 主机名
     * @param hostname 主机名
     * @throws ssl_exception 已连接时抛出
     */
    void set_sni_hostname(string hostname);

    /**
     * @brief 获取 SNI 主机名
     * @return SNI 主机名
     */
    NEFORCE_NODISCARD const string& sni_hostname() const noexcept;

    /**
     * @brief 加载 CA 证书文件
     * @param ca_file CA 证书文件路径
     * @return 加载成功返回 true
     */
    bool load_ca_file(const path& ca_file);

    /**
     * @brief 加载 CA 证书目录
     * @param ca_path CA 证书目录路径
     * @return 加载成功返回 true
     */
    bool load_ca_path(const path& ca_path);

    /**
     * @brief 获取对等方证书信息
     * @return 证书信息字符串
     */
    NEFORCE_NODISCARD string peer_certificate_info() const;

    /**
     * @brief 获取当前密码套件名称
     * @return 密码套件名称
     */
    NEFORCE_NODISCARD string cipher_name() const;

    /**
     * @brief 获取当前协议版本
     * @return 协议版本字符串
     */
    NEFORCE_NODISCARD string protocol_version() const;

    /**
     * @brief 检查是否有 SSL 上下文
     * @return 有返回 true
     */
    NEFORCE_NODISCARD bool has_ssl_context() const noexcept;

    /**
     * @brief 检查 SSL 是否已初始化
     * @return 已初始化返回 true
     */
    NEFORCE_NODISCARD bool is_ssl_initialized() const noexcept;

    /**
     * @brief 设置跨连接 TLS 会话缓存
     * @param cache 会话缓存
     */
    void set_session_cache(shared_ptr<ssl_session_cache> cache);

    /**
     * @brief 获取 SSL socket 引用
     * @return SSL socket 引用
     * @throws value_exception SSL 未就绪时抛出
     */
    NEFORCE_NODISCARD ssl_socket& get_ssl_socket();

    /**
     * @brief 获取 SSL socket 常量引用
     * @return SSL socket 常量引用
     * @throws value_exception SSL 未就绪时抛出
     */
    NEFORCE_NODISCARD const ssl_socket& get_ssl_socket() const;
};

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_TCP_TCP_CLIENT_HPP__
