#ifndef NEFORCE_NETWORK_HTTP_HTTP3_TRANSPORT_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_TRANSPORT_HPP__

/**
 * @file http3_transport.hpp
 * @brief HTTP/3 传输抽象与内存回环传输
 */

#include "NeForce/network/http/http3/http3_protocol.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @enum http3_send_result
 * @brief HTTP/3 传输写入结果
 */
enum class http3_send_result : uint8_t {
    accepted,    ///< 完整写入已被传输层接收，可能仍在等待发送
    would_block, ///< 待发送队列已满，本次写入未被消费
    failed       ///< 流参数无效或连接无法继续发送
};


/**
 * @class http3_transport
 * @brief HTTP/3 的 QUIC 流传输抽象
 *
 * 每个端点维护自己的双向/单向流编号空间。
 */
class NEFORCE_API http3_transport {
public:
    /**
     * @brief 收到对端流重置或停止发送的通知
     */
    using stream_error_handler = function<void(uint64_t, uint64_t)>;

    /**
     * @brief 启用手工接收流控
     */
    virtual void set_manual_receive_credit(bool /*unused*/) {}

    /**
     * @brief 归还该流上已消费的字节额度
     */
    virtual void consume_stream_data(uint64_t /*unused*/, size_t /*unused*/) {}

    /**
     * @brief 取消指定请求流
     */
    virtual void cancel_stream(uint64_t /*unused*/, http3_error /*unused*/) {}

    /**
     * @brief 以应用协议错误关闭连接
     */
    virtual void close_connection(http3_error /*unused*/) {}

    /**
     * @brief 设置对端流错误回调
     */
    virtual void set_stream_error_handler(stream_error_handler /*unused*/) {}

    using receive_handler =
            function<void(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin)>;

    virtual ~http3_transport() = default;

    /**
     * @brief 查询传输是否仍可处理流数据
     * @return 传输未关闭或失败时返回 true
     */
    NEFORCE_NODISCARD virtual bool connected() const noexcept { return true; }

    /**
     * @brief 设置接收回调
     * @param handler 收到流数据时调用
     *
     * 清除回调时等待正在执行的回调退出，回调内不得再次设置或清除。
     */
    virtual void set_receive_handler(receive_handler handler) = 0;

    /**
     * @brief 打开双向流
     * @return 流 ID
     */
    virtual uint64_t open_bidirectional() = 0;

    /**
     * @brief 打开单向流
     * @return 流 ID
     */
    virtual uint64_t open_unidirectional() = 0;

    /**
     * @brief 发送流数据
     * @param stream_id 流 ID
     * @param unidirectional 是否为单向流
     * @param data 数据，可为空
     * @param len 长度
     * @param fin 是否结束发送方向
     * @return 写入是否被完整接收，或被拒绝的原因
     */
    virtual http3_send_result send_stream(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len,
                                          bool fin) = 0;
};

/**
 * @class http3_memory_pair
 * @brief 进程回环 HTTP/3 传输对
 */
class NEFORCE_API http3_memory_pair {
public:
    http3_memory_pair();
    ~http3_memory_pair();

    http3_memory_pair(const http3_memory_pair&) = delete;
    http3_memory_pair& operator=(const http3_memory_pair&) = delete;

    /**
     * @brief 客户端端点
     * @return 传输引用
     */
    NEFORCE_NODISCARD http3_transport& client();

    /**
     * @brief 服务端端点
     * @return 传输引用
     */
    NEFORCE_NODISCARD http3_transport& server();

private:
    struct endpoint;
    endpoint* client_;
    endpoint* server_;
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_TRANSPORT_HPP__
