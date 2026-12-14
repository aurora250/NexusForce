#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_UDP_TRANSPORT_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_UDP_TRANSPORT_HPP__

/**
 * @file quic_udp_transport.hpp
 * @brief QUIC UDP 传输与 HTTP/3 transport 适配
 */

#include "NeForce/core/crypto/x509_store.hpp"
#include "NeForce/core/time/duration.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/network/http/http3/http3_transport.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @class quic_udp_transport
 * @brief QUIC HTTP/3 传输
 */
class NEFORCE_API quic_udp_transport final : public http3_transport {
public:
    using receive_handler = http3_transport::receive_handler;

    quic_udp_transport();
    ~quic_udp_transport() override;

    quic_udp_transport(const quic_udp_transport&) = delete;
    quic_udp_transport& operator=(const quic_udp_transport&) = delete;

    void set_receive_handler(receive_handler handler) override;

    /**
     * @brief 安装接收回调前选择是否由调用方归还接收额度
     */
    void set_manual_receive_credit(bool enabled) override;

    /**
     * @brief 归还指定流中已经交付并消费的字节
     */
    void consume_stream_data(uint64_t stream_id, size_t size) override;

    /**
     * @brief 停止此流的发送和接收
     */
    void cancel_stream(uint64_t stream_id, http3_error error) override;

    /**
     * @brief 发送 HTTP/3 应用错误并关闭连接
     */
    void close_connection(http3_error error) override;

    /**
     * @brief 等待待发 1-RTT 数据发出并获对端确认
     * @param timeout 最长等待时间
     * @return 排空成功时返回 true，关闭或超时返回 false
     * @note 调用前应停止应用写入，不得在接收回调中等待
     */
    bool drain(milliseconds timeout);

    /**
     * @brief 请求轮换 1-RTT 发送密钥并发送探测包
     * @return 握手已确认、当前阶段的包已获确认且更新已发出时返回 true
     */
    bool request_key_update();

    /**
     * @brief 设置对端流错误回调
     */
    void set_stream_error_handler(stream_error_handler handler) override;

    uint64_t open_bidirectional() override;

    uint64_t open_unidirectional() override;

    http3_send_result send_stream(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len,
                                  bool fin) override;

    /**
     * @brief 预留的本地端口迁移入口
     * @param new_port 请求的本地端口
     * @return 当前固定使用握手地址，始终返回 false
     */
    bool migrate(ports new_port);

    NEFORCE_NODISCARD bool connected() const noexcept override;

    /**
     * @brief 获取平滑 RTT
     * @return 最近一次 ACK 处理后的 smoothed_rtt，尚未有样本时为 0
     */
    NEFORCE_NODISCARD milliseconds smoothed_rtt() const noexcept;

    /**
     * @brief 获取当前拥塞窗口
     * @return 拥塞窗口字节数
     */
    NEFORCE_NODISCARD uint64_t cwnd() const noexcept;

    /**
     * @brief 获取当前在途字节数
     * @return 已发送但尚未确认或判定丢失的字节数
     */
    NEFORCE_NODISCARD uint64_t bytes_in_flight() const noexcept;

    /**
     * @brief 获取累计判定丢失的包数
     * @return 丢包计数
     */
    NEFORCE_NODISCARD uint64_t lost_packets() const noexcept;

    /**
     * @brief 获取累计被 ACK 确认的包数
     * @return 确认包计数
     */
    NEFORCE_NODISCARD uint64_t acked_packets() const noexcept;

    /**
     * @brief 获取累计重传包数
     * @return 由丢包检测或 PTO 触发的重传包计数
     */
    NEFORCE_NODISCARD uint64_t retransmitted_packets() const noexcept;

private:
    friend class quic_udp_client;
    friend class quic_udp_server;

    struct impl;
    unique_ptr<impl> impl_;
};

/**
 * @class quic_udp_client
 * @brief QUIC 客户端握手入口
 */
class NEFORCE_API quic_udp_client {
public:
    /**
     * @brief 建立 QUIC + TLS 1.3 连接
     * @param host 服务端地址，同时用于证书主机名校验
     * @param port 服务端端口
     * @param verify_peer 是否校验证书链与主机名
     * @param timeout 超时
     * @param certificate_pem
     * @param private_key_pem
     * @param trust_store
     * @return 传输对象，失败返回空
     *
     * 开启校验时使用系统根证书作为信任库，自签名或私有 CA 签发的服务端会在握手阶段失败。
     */
    static shared_ptr<quic_udp_transport> connect(const string& host, ports port, bool verify_peer = true,
                                                  milliseconds timeout = milliseconds(5000),
                                                  const string& certificate_pem = {},
                                                  const string& private_key_pem = {},
                                                  shared_ptr<const x509_store> trust_store = {});
};

/**
 * @class quic_udp_server
 * @brief QUIC 服务端握手入口
 */
class NEFORCE_API quic_udp_server {
public:
    /**
     * @brief 绑定 UDP 监听端口并配置 TLS 身份
     * @param port 监听端口，0 表示分配临时端口
     * @param certificate_pem 服务端证书链
     * @param private_key_pem 服务端私钥
     * @param require_client_certificate 是否要求客户端证书
     * @param client_trust_store 用于客户端认证的显式信任库
     * @throws value_exception 要求客户端证书但未提供信任库
     */
    quic_udp_server(ports port, string certificate_pem, string private_key_pem, bool require_client_certificate = false,
                    shared_ptr<const x509_store> client_trust_store = {});

    ~quic_udp_server();

    quic_udp_server(const quic_udp_server&) = delete;
    quic_udp_server& operator=(const quic_udp_server&) = delete;

    /**
     * @brief 接受一个 QUIC 连接并完成握手
     * @param timeout 超时
     * @return 传输对象，失败返回空
     */
    shared_ptr<quic_udp_transport> accept(milliseconds timeout = milliseconds(5000));

    NEFORCE_NODISCARD ports port() const noexcept;

private:
    struct impl;
    unique_ptr<impl> impl_;
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
