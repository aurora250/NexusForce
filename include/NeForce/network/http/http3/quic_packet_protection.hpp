#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_PACKET_PROTECTION_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_PACKET_PROTECTION_HPP__

/**
 * @file quic_packet_protection.hpp
 * @brief QUIC v1 包头保护与 AEAD 包保护
 */

#include "NeForce/network/http/http3/quic_crypto.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @brief 受保护的 QUIC 包及其解析元数据
 */
struct NEFORCE_API quic_protected_packet {
    byte_vector bytes;          ///< 完整 UDP 负载
    uint64_t packet_number = 0; ///< 包号
    size_t header_length = 0;   ///< 首部长度
};

/**
 * @brief 保护一个 QUIC 包
 * @param keys 包保护密钥
 * @param long_header 是否长首部
 * @param long_type 长首部类型
 * @param dcid 目标连接 ID
 * @param scid 源连接 ID
 * @param packet_number 包号
 * @param payload 明文帧
 * @return 受保护包
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_protect_packet(const quic_packet_keys& keys, bool long_header,
                                                              uint8_t long_type, const byte_vector& dcid,
                                                              const byte_vector& scid, uint64_t packet_number,
                                                              const byte_vector& payload);

/**
 * @brief 解析并解密一个 QUIC 包
 * @param keys 包保护密钥
 * @param packet 完整 UDP 负载
 * @param long_header 输出是否长首部
 * @param long_type 输出长首部类型
 * @param dcid 输出目标连接 ID
 * @param scid 输出源连接 ID
 * @param packet_number 输出包号
 * @param payload 输出明文帧
 * @return 成功返回 true
 */
NEFORCE_API bool quic_unprotect_packet(const quic_packet_keys& keys, const_byte_view packet, bool& long_header,
                                       uint8_t& long_type, byte_vector& dcid, byte_vector& scid,
                                       uint64_t& packet_number, byte_vector& payload);

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
