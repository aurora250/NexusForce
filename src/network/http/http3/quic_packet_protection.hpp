#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_PACKET_PROTECTION_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_PACKET_PROTECTION_HPP__
#include "quic_crypto.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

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
                                                              const byte_vector& payload, bool key_phase = false,
                                                              const byte_vector& initial_token = {});

/**
 * @brief 校验 QUIC v1 Retry 完整性标签，使用客户端原始目的连接 ID
 */
NEFORCE_API bool quic_verify_retry_integrity(const_byte_view packet, const byte_vector& original_dcid);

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

/**
 * @brief 解密数据报首个 QUIC 包，并根据已接收包号还原截断包号
 * @param keys 包保护密钥
 * @param packet 数据报
 * @param long_header 输出是否长首部
 * @param long_type 输出长首部类型
 * @param dcid 输出目的连接 ID
 * @param scid 输出源连接 ID
 * @param packet_number 输出完整包号
 * @param payload 输出明文帧
 * @param largest_received 同一包号空间中已认证的最大包号
 * @param consumed 输出单个包的边界
 * @param short_cid_length 短首部目的连接 ID 长度
 * @param key_phase
 * @param reserved_bits_invalid
 * @return 认证并解密成功时返回 true
 */
NEFORCE_API bool quic_unprotect_packet(const quic_packet_keys& keys, const_byte_view packet, bool& long_header,
                                       uint8_t& long_type, byte_vector& dcid, byte_vector& scid,
                                       uint64_t& packet_number, byte_vector& payload,
                                       optional<uint64_t> largest_received, size_t* consumed, size_t short_cid_length,
                                       bool* key_phase = nullptr, bool* reserved_bits_invalid = nullptr);

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
