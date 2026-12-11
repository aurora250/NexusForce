#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_UDP_TRANSPORT_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_UDP_TRANSPORT_HPP__

/**
 * @file quic_udp_transport.hpp
 * @brief QUIC UDP 传输与 HTTP/3 transport 适配
 */

#include "NeForce/network/http/http3/http3_transport.hpp"
#include "NeForce/network/http/http3/quic_crypto.hpp"
#include "NeForce/network/http/http3/quic_tls13.hpp"
#include "NeForce/network/udp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @class quic_udp_transport
 * @brief 基于自研 QUIC 的 HTTP/3 传输
 */
class NEFORCE_API quic_udp_transport final : public http3_transport {
public:
    using receive_handler = http3_transport::receive_handler;

    quic_udp_transport();
    ~quic_udp_transport() override;

    quic_udp_transport(const quic_udp_transport&) = delete;
    quic_udp_transport& operator=(const quic_udp_transport&) = delete;

    void set_receive_handler(receive_handler handler) override;
    uint64_t open_bidirectional() override;
    uint64_t open_unidirectional() override;
    void send_stream(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin) override;

    /**
     * @brief 发送 PATH_CHALLENGE 并迁移到新本地端口
     * @param new_port 新本地端口，0 表示任意
     * @return 成功返回 true
     */
    bool migrate(uint16_t new_port);

    NEFORCE_NODISCARD bool connected() const noexcept;

private:
    friend class quic_udp_client;
    friend class quic_udp_server;

    struct impl;
    unique_ptr<impl> impl_;
};

/**
 * @class quic_udp_client
 * @brief 自研 QUIC 客户端握手入口
 */
class NEFORCE_API quic_udp_client {
public:
    /**
     * @brief 建立 QUIC + TLS 1.3 连接
     * @param host 服务端地址，同时用于证书主机名校验
     * @param port 服务端端口
     * @param verify_peer 是否校验证书链与主机名
     * @param timeout 超时
     * @return 传输对象，失败返回空
     *
     * 开启校验时使用系统根证书作为信任库，自签名或私有 CA 签发的服务端会在握手阶段失败。
     */
    static shared_ptr<quic_udp_transport> connect(const string& host, uint16_t port, bool verify_peer = true,
                                                  milliseconds timeout = milliseconds(5000));
};

/**
 * @class quic_udp_server
 * @brief 自研 QUIC 服务端握手入口
 */
class NEFORCE_API quic_udp_server {
public:
    quic_udp_server(uint16_t port, string certificate_pem, string private_key_pem);
    ~quic_udp_server();

    quic_udp_server(const quic_udp_server&) = delete;
    quic_udp_server& operator=(const quic_udp_server&) = delete;

    /**
     * @brief 接受一个 QUIC 连接并完成握手
     * @param timeout 超时
     * @return 传输对象，失败返回空
     */
    shared_ptr<quic_udp_transport> accept(milliseconds timeout = milliseconds(5000));

    NEFORCE_NODISCARD uint16_t port() const noexcept;

private:
    struct impl;
    unique_ptr<impl> impl_;
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
