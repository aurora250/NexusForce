#ifndef NEFORCE_NETWORK_HTTP_HTTP3_SERVER_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_SERVER_HPP__

/**
 * @file http3_server.hpp
 * @brief HTTP/3 服务端
 *
 * 基于 http3_transport 与 http_router 处理请求，不包含 UDP/TLS/QUIC 连接实现。
 */

#include "NeForce/network/http/http3/http3_protocol.hpp"
#include "NeForce/network/http/http3/http3_transport.hpp"
#include "NeForce/network/http/http_router.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @class http3_server
 * @brief HTTP/3 同步服务端
 */
class NEFORCE_API http3_server {
public:
    using error_handler = function<void(const string&)>;

private:
    http3_transport& transport_;
    http_router& router_;
    http3_session session_;
    http3_message_codec codec_;
    error_handler error_handler_;
    uint64_t control_stream_ = 0;
    bool started_ = false;

    void handle_stream(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin);
    void handle_request(uint64_t stream_id, const http3_request_head& head, string_view body);

public:
    /**
     * @brief 构造服务端
     * @param transport QUIC 传输
     * @param router 路由
     */
    http3_server(http3_transport& transport, http_router& router);

    http3_server(const http3_server&) = delete;
    http3_server& operator=(const http3_server&) = delete;

    /**
     * @brief 启动服务端控制流并注册接收回调
     */
    void start();

    /**
     * @brief 停止接收新流
     */
    void stop();

    /**
     * @brief 设置错误回调
     * @param handler 错误处理
     */
    void set_error_handler(error_handler handler);

    NEFORCE_NODISCARD bool started() const noexcept;

    NEFORCE_NODISCARD uint64_t control_stream() const noexcept;
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_SERVER_HPP__
