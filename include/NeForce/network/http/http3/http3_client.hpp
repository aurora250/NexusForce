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
#include "NeForce/core/utility/byte_size.hpp"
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
    uint16_t status = 0;                                                              ///< HTTP 状态码
    flat_unordered_map<string, vector<string>> headers;                               ///< 响应头
    string body;                                                                      ///< 响应正文
    flat_unordered_map<string, vector<string>> trailers;                              ///< 响应 trailers
    http_stream_completion stream_completion = http_stream_completion::not_streaming; ///< 流式交换结果
    string stream_error;                                                              ///< 流式交换失败说明
    bool request_unprocessed = false; ///< 对端明确拒绝处理或尚未发送请求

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

    NEFORCE_NODISCARD bool is_success() const noexcept {
        return status >= 200 && status < 300 &&
               (stream_completion == http_stream_completion::not_streaming ||
                stream_completion == http_stream_completion::complete);
    }
};


/**
 * @class http3_client
 * @brief HTTP/3 客户端
 */
class NEFORCE_API http3_client {
public:
    /**
     * @brief 流式响应回调，在请求调用线程执行
     * @warning 回调中不得重入同一个客户端
     */
    struct response_sink {
        function<bool(const http3_client_response&)> on_headers; ///< 最终响应头回调
        function<bool(string_view)> on_data;                     ///< 正文回调，返回 false 中止
        function<bool()> cancelled;                              ///< 查询是否取消
    };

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
     * @throws http_exception 无法打开或发送控制流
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
     * @brief 发送请求并限制缓冲的响应正文大小
     * @param request 请求
     * @param timeout 超时
     * @param max_response_size 响应正文大小上限
     * @return 完整响应
     * @throws http_exception 响应超限、截断、超时或传输失败
     */
    NEFORCE_NODISCARD http3_client_response request(const http_client_request& request, milliseconds timeout,
                                                    byte_size max_response_size);

    /**
     * @brief 增量接收响应，返回响应头与尾部字段
     * @param request 请求
     * @param headers_timeout 等待最终响应头的超时
     * @param idle_timeout 正文空闲超时
     * @param max_response_size 累计正文大小上限
     * @param sink 响应回调
     * @return 响应元数据，正文经回调交付
     * @throws http_exception 无法启动客户端控制流
     */
    NEFORCE_NODISCARD http3_client_response request_stream(const http_client_request& request,
                                                           milliseconds headers_timeout, milliseconds idle_timeout,
                                                           byte_size max_response_size, const response_sink& sink);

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

    /**
     * @brief 检查此连接是否仍可发起新的请求
     */
    NEFORCE_NODISCARD bool accepting_requests() const noexcept;

    /**
     * @brief 设置单个流式响应在内存中排队等待回调消费的最大正文字节数
     * @param limit 排队上限，0 表示恢复默认 1MB
     * @note 传输层信用仅在调用方消费分块后归还，超限会以取消当前流结束交换
     */
    void set_max_stream_queue_bytes(byte_size limit) noexcept;

private:
    struct exchange_state;
    struct peer_state;

    http3_transport& transport_;
    http3_settings settings_;
    http3_message_codec codec_;
    mutex start_mutex_;
    mutable mutex mutex_;
    unique_ptr<peer_state> peer_;
    condition_variable completed_;
    flat_unordered_map<uint64_t, shared_ptr<exchange_state>> exchanges_;
    byte_size max_stream_queue_bytes_{1_MB};
    uint64_t control_stream_ = 0;
    atomic<bool> started_{false};

    void handle_stream(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin);
    void handle_stream_error(uint64_t stream_id, uint64_t error);
    http3_client_response exchange(const http_client_request& request, milliseconds headers_timeout,
                                   milliseconds idle_timeout, byte_size max_response_size, const response_sink* sink);
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_CLIENT_HPP__
