#ifndef NEFORCE_NETWORK_HTTP_PROXY_WEBSOCKET_PROXY_HPP__
#define NEFORCE_NETWORK_HTTP_PROXY_WEBSOCKET_PROXY_HPP__

/**
 * @file websocket_proxy.hpp
 * @brief WebSocket 反向代理
 */

#include "NeForce/network/http/http_server.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/network/tcp/tcp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTPFilter HTTP 过滤器
 * @{
 */

/**
 * @struct websocket_proxy_backend
 * @brief WebSocket 反向代理后端端点
 */
struct websocket_proxy_backend {
    string host;         ///< 后端主机名或 IP 字面量
    ports port;          ///< 后端端口
    string scheme{"ws"}; ///< "ws" 使用明文 TCP，"wss" 使用 TLS
};

/**
 * @struct websocket_proxy_config
 * @brief WebSocket 反向代理配置
 */
struct websocket_proxy_config {
    websocket_proxy_backend backend; ///< 后端端点
    string path_prefix;              ///< 仅接管该路径前缀，为空表示接管全部路径
    bool strip_path_prefix{true};    ///< 转发前是否删除 path_prefix
    vector<string> allowed_targets;  ///< 允许的入站 Host 白名单，为空表示不限制

    milliseconds connect_timeout{5000};   ///< 后端连接超时
    milliseconds handshake_timeout{5000}; ///< 握手请求/响应读写超时
    milliseconds idle_timeout{60000};     ///< 双向空闲超时，0 表示不限制
    milliseconds send_timeout{30000};     ///< 单次转发写入超时

    bool verify_backend_ssl{true};       ///< 是否校验 wss 后端证书
    path ca_file;                        ///< wss 校验用 CA 文件，为空表示未配置
    path ca_path;                        ///< wss 校验用 CA 目录，为空表示未配置
    bool passthrough_host_header{false}; ///< 是否透传入站 Host
    bool rewrite_origin{false};          ///< 是否把 Origin 改写为后端来源
    string origin_override;              ///< 非空时强制使用该 Origin
    bool append_forwarded_headers{true}; ///< 是否追加 X-Forwarded-For/Proto/Host
    byte_size relay_buffer_size{16_KB};  ///< 双向透传缓冲区大小
    size_t max_connections{64};          ///< 最大并发中继连接数
    size_t worker_threads{16};           ///< 中继工作线程上限
};


/**
 * @class websocket_proxy
 * @brief WebSocket 反向代理
 *
 * 通过 http_server 的协议升级入口接管 "websocket" 升级请求，
 * 支持背压与半关闭传播。
 *
 * 使用示例：
 * @code
 * websocket_proxy_config config;
 * config.backend = {"127.0.0.1", ports(9000), "ws"};
 * config.path_prefix = "/ws";
 * websocket_proxy proxy(move(config));
 * proxy.install(server);   // 注册 http_server 的 websocket 升级处理器
 * server.start();
 * @endcode
 *
 * @note 仅支持 http_server 的同步 HTTP/1 处理路径
 */
class NEFORCE_API websocket_proxy {
public:
    /**
     * @brief 构造 WebSocket 反向代理
     * @param config 代理配置
     */
    explicit websocket_proxy(websocket_proxy_config config);

    /**
     * @brief 停止中继并关闭所有连接
     */
    ~websocket_proxy();

    websocket_proxy(websocket_proxy&&) noexcept;
    websocket_proxy& operator=(websocket_proxy&&) noexcept;
    websocket_proxy(const websocket_proxy&) = delete;
    websocket_proxy& operator=(const websocket_proxy&) = delete;

    /**
     * @brief 获取当前配置
     * @return 配置的常量引用
     */
    NEFORCE_NODISCARD const websocket_proxy_config& config() const noexcept;

    /**
     * @brief 判断入站 Host 是否命中目标白名单
     * @param host_header 入站请求的 Host 头值
     * @return 允许返回 true
     */
    NEFORCE_NODISCARD bool is_target_allowed(string_view host_header) const;

    /**
     * @brief 处理一次 WebSocket 升级请求
     * @param request 已解析的入站升级请求
     * @param client_socket 入站原始 socket
     * @return 已接管该连接返回 true，交还 http_server 处理返回 false
     */
    NEFORCE_NODISCARD bool handle_upgrade(http_request& request, tcp_socket* client_socket) const;

    /**
     * @brief 把代理注册到 http_server 的 "websocket" 协议升级入口
     * @param server 目标服务器
     */
    void install(http_server& server) const;

private:
    struct impl;
    shared_ptr<impl> impl_;
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_PROXY_WEBSOCKET_PROXY_HPP__
