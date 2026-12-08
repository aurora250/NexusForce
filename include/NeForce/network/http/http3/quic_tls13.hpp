#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_TLS13_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_TLS13_HPP__

/**
 * @file quic_tls13.hpp
 * @brief TLS 1.3 握手状态机
 *
 * 实现 X25519 + TLS_AES_128_GCM_SHA256 的完整 1-RTT 握手消息、transcript、
 * 密钥调度、CertificateVerify 与 Finished 校验。
 */

#include "NeForce/core/string/string.hpp"
#include "NeForce/network/http/http3/quic_crypto.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct quic_tls13_exception
 * @brief TLS 1.3 握手异常
 */
NEFORCE_ERROR_BUILD_FINAL_CLASS(quic_tls13_exception, value_exception, "QUIC TLS 1.3 Handshake Error.")

/** @} */ // Exceptions

NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @struct quic_tls13_config
 * @brief TLS 1.3 端点配置
 */
struct NEFORCE_API quic_tls13_config {
    string certificate_pem;           ///< 服务端证书链 PEM
    string private_key_pem;           ///< 服务端私钥 PEM
    string alpn = "h3";               ///< ALPN
    byte_vector transport_parameters; ///< QUIC transport parameters 扩展内容
    bool verify_peer = false;         ///< 是否校验证书签名
};

/**
 * @class quic_tls13_client
 * @brief TLS 1.3 客户端握手
 */
class NEFORCE_API quic_tls13_client {
private:
    quic_tls13_config config_;
    byte_vector transcript_;
    byte_vector private_key_;
    byte_vector public_key_;
    byte_vector client_hello_;
    quic_tls13_key_schedule schedule_;
    byte_vector server_hello_;
    byte_vector server_flight_;
    bool hello_complete_ = false;
    bool complete_ = false;

public:
    explicit quic_tls13_client(quic_tls13_config config);

    /**
     * @brief 生成 ClientHello 并记录 transcript
     * @return ClientHello 握手消息
     */
    NEFORCE_NODISCARD byte_vector make_client_hello();

    /**
     * @brief 处理 ServerHello
     * @param server_hello ServerHello 握手消息
     * @return 成功返回 true
     */
    bool accept_server_hello(string_view server_hello);

    /**
     * @brief 处理服务端加密握手消息并生成客户端 Finished
     * @param server_flight EncryptedExtensions..Finished 明文拼接
     * @param client_finished 输出客户端 Finished 握手消息
     * @return 成功返回 true
     */
    bool accept_server_flight(string_view server_flight, byte_vector& client_finished);

    NEFORCE_NODISCARD bool hello_complete() const noexcept { return hello_complete_; }
    NEFORCE_NODISCARD bool complete() const noexcept { return complete_; }
    NEFORCE_NODISCARD const quic_tls13_key_schedule& secrets() const noexcept { return schedule_; }
    NEFORCE_NODISCARD quic_packet_keys client_handshake_keys() const;
    NEFORCE_NODISCARD quic_packet_keys server_handshake_keys() const;
    NEFORCE_NODISCARD quic_packet_keys client_application_keys() const;
    NEFORCE_NODISCARD quic_packet_keys server_application_keys() const;
    NEFORCE_NODISCARD const byte_vector& client_hello_bytes() const noexcept { return client_hello_; }
};

/**
 * @class quic_tls13_server
 * @brief TLS 1.3 服务端握手
 */
class NEFORCE_API quic_tls13_server {
private:
    quic_tls13_config config_;
    byte_vector transcript_;
    byte_vector private_key_;
    byte_vector public_key_;
    quic_tls13_key_schedule schedule_;
    byte_vector client_hello_;
    byte_vector server_finished_transcript_;
    bool complete_ = false;

public:
    explicit quic_tls13_server(quic_tls13_config config);

    /**
     * @brief 处理 ClientHello 并生成 ServerHello 与加密握手消息
     * @param client_hello ClientHello 握手消息
     * @param server_hello 输出 ServerHello
     * @param server_flight 输出 EncryptedExtensions..Finished 明文拼接
     * @return 成功返回 true
     */
    bool accept_client_hello(string_view client_hello, byte_vector& server_hello, byte_vector& server_flight);

    /**
     * @brief 校验客户端 Finished
     * @param client_finished 客户端 Finished 握手消息
     * @return 成功返回 true
     */
    bool accept_client_finished(string_view client_finished);

    NEFORCE_NODISCARD bool complete() const noexcept { return complete_; }
    NEFORCE_NODISCARD const quic_tls13_key_schedule& secrets() const noexcept { return schedule_; }
    NEFORCE_NODISCARD quic_packet_keys client_handshake_keys() const;
    NEFORCE_NODISCARD quic_packet_keys server_handshake_keys() const;
    NEFORCE_NODISCARD quic_packet_keys client_application_keys() const;
    NEFORCE_NODISCARD quic_packet_keys server_application_keys() const;
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_QUIC_TLS13_HPP__
