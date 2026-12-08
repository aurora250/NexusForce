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
 * @class http3_transport
 * @brief HTTP/3 的 QUIC 流传输抽象
 *
 * 每个端点维护自己的双向/单向流编号空间。
 */
class NEFORCE_API http3_transport {
public:
    using receive_handler =
            function<void(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin)>;

    virtual ~http3_transport() = default;

    /**
     * @brief 设置接收回调
     * @param handler 收到流数据时调用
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
     */
    virtual void send_stream(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin) = 0;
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
