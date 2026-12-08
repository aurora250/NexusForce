#ifndef NEFORCE_NETWORK_HTTP_HTTP3_CLIENT_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_CLIENT_HPP__

/**
 * @file http3_client.hpp
 * @brief HTTP/3 客户端
 *
 * 基于 http3_transport 的流抽象实现请求、响应、trailers 与超时。
 */

#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/network/http/http3/http3_protocol.hpp"
#include "NeForce/network/http/http3/http3_transport.hpp"
#include "NeForce/network/http/http_client_message.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @struct http3_client_response
 * @brief HTTP/3 客户端响应
 */
struct NEFORCE_API http3_client_response {
    uint16_t status = 0;                                 ///< HTTP 状态码
    flat_unordered_map<string, vector<string>> headers;  ///< 响应头
    string body;                                         ///< 响应正文
    flat_unordered_map<string, vector<string>> trailers; ///< 响应 trailers

    /**
     * @brief 获取第一个响应头
     * @param name 头名称
     * @return 头值，不存在返回空
     */
    NEFORCE_NODISCARD string_view header(const string& name) const;

    /**
     * @brief 获取同名响应头全部值
     * @param name 头名称
     * @return 值列表
     */
    NEFORCE_NODISCARD const vector<string>& headers_all(const string& name) const;

    /**
     * @brief 获取第一个 trailer
     * @param name 字段名
     * @return 字段值
     */
    NEFORCE_NODISCARD string_view trailer(const string& name) const;

    NEFORCE_NODISCARD bool is_success() const noexcept { return status >= 200 && status < 300; }
};

/**
 * @class http3_client
 * @brief HTTP/3 客户端
 */
class NEFORCE_API http3_client {
public:
    /**
     * @brief 构造客户端
     * @param transport 已建立连接的 QUIC 传输
     */
    explicit http3_client(http3_transport& transport);

    ~http3_client();

    http3_client(const http3_client&) = delete;
    http3_client& operator=(const http3_client&) = delete;

    /**
     * @brief 启动客户端控制流
     */
    void start();

    /**
     * @brief 发送请求并等待响应
     * @param request 请求
     * @param timeout 超时
     * @return 响应
     * @throws http_exception 超时、传输失败或 HTTP/3 消息错误
     */
    NEFORCE_NODISCARD http3_client_response request(const http_client_request& request,
                                                    milliseconds timeout = milliseconds(5000));

    /**
     * @brief 发送 GET 请求
     * @param url 完整 URL
     * @param headers 额外请求头
     * @param timeout 超时
     * @return 响应
     */
    NEFORCE_NODISCARD http3_client_response get(const string& url,
                                                const flat_unordered_map<string, string>& headers = {},
                                                milliseconds timeout = milliseconds(5000));

    /**
     * @brief 发送 POST 请求
     * @param url 完整 URL
     * @param body 正文
     * @param content_type Content-Type
     * @param timeout 超时
     * @return 响应
     */
    NEFORCE_NODISCARD http3_client_response post(const string& url, const string& body,
                                                 const string& content_type = "application/octet-stream",
                                                 milliseconds timeout = milliseconds(5000));

    NEFORCE_NODISCARD bool started() const noexcept;

private:
    struct exchange_state;

    http3_transport& transport_;
    http3_settings settings_;
    http3_message_codec codec_;
    mutex mutex_;
    condition_variable completed_;
    flat_unordered_map<uint64_t, shared_ptr<exchange_state>> exchanges_;
    uint64_t control_stream_ = 0;
    bool started_ = false;
    bool qpack_encoder_started_ = false;

    void handle_stream(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin);
    void ensure_qpack_encoder_stream();
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_CLIENT_HPP__
