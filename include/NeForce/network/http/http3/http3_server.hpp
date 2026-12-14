#ifndef NEFORCE_NETWORK_HTTP_HTTP3_SERVER_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_SERVER_HPP__

/**
 * @file http3_server.hpp
 * @brief HTTP/3 服务端
 *
 * 基于 http3_transport 与 http_router 处理请求，不包含 UDP/TLS/QUIC 连接实现。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/time/duration.hpp"
#include "NeForce/network/http/http3/http3_protocol.hpp"
#include "NeForce/network/http/http3/http3_transport.hpp"
#include "NeForce/network/http/http_router.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

class http_server;


/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @brief 单个 HTTP/3 连接的响应调度配置
 */
struct http3_server_options {
    size_t response_workers = 2;                 ///< 响应工作线程数
    size_t max_pending_requests = 32;            ///< 排队与执行中的请求数上限
    byte_size max_pending_bytes = 16_MB; ///< 已接纳请求的正文与字段字节预算
};


/**
 * @class http3_server
 * @brief HTTP/3 服务端
 * @note 正文写入器只能在生成器调用期间同步使用，返回 false 后应停止生成
 */
class NEFORCE_API http3_server {
    friend class http_server;

public:
    using error_handler = function<void(const string&)>; ///< 错误回调

private:
    http3_transport& transport_;
    http_router& router_;
    http_server* application_ = nullptr;
    http3_session session_;
    struct response_queue;
    unique_ptr<response_queue> responses_;
    error_handler error_handler_;
    uint64_t control_stream_ = 0;

    void handle_stream(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin);
    void handle_request(uint64_t stream_id, const http3_request_head& head, string_view body,
                        const atomic<bool>& cancelled);
    void report_error(const string& message) const noexcept;

public:
    /**
     * @brief 构造服务端
     * @param transport QUIC 传输
     * @param router 路由
     */
    http3_server(http3_transport& transport, http_router& router);

    /**
     * @brief 使用指定的响应调度配置构造服务端
     * @param transport QUIC 传输
     * @param router 路由
     * @param options 响应调度配置
     * @throws value_exception 任一限制为零时抛出
     */
    http3_server(http3_transport& transport, http_router& router, const http3_server_options& options);

    /**
     * @brief 停止接收并等待当前回调退出
     */
    ~http3_server();

    http3_server(const http3_server&) = delete;
    http3_server& operator=(const http3_server&) = delete;

    /**
     * @brief 启动服务端控制流并注册接收回调
     */
    void start();

    /**
     * @brief 发送 GOAWAY 并停止接纳新请求，保留已接纳的请求
     * @return GOAWAY 已被传输接管时返回 true，失败时可重试
     */
    bool start_graceful_shutdown();

    /**
     * @brief 等待已接纳的响应任务退出
     * @param timeout 最长等待时间
     * @return 已停止接纳且任务全部退出时返回 true；不保证 QUIC 已确认写入
     */
    bool drain(milliseconds timeout);

    /**
     * @brief 停止接收新流
     *
     * 等待工作线程退出，不得从本服务端的路由、正文生成器或错误回调调用。
     */
    void stop();

    /**
     * @brief 设置错误回调
     * @param handler 错误处理
     */
    void set_error_handler(error_handler handler);

    /**
     * @brief 查询是否已启动
     */
    NEFORCE_NODISCARD bool started() const noexcept;

    /**
     * @brief 获取本端控制流 ID
     */
    NEFORCE_NODISCARD uint64_t control_stream() const noexcept;
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_SERVER_HPP__
