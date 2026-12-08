#ifndef NEFORCE_NETWORK_HTTP_QUIC_PROTOCOL_HPP__
#define NEFORCE_NETWORK_HTTP_QUIC_PROTOCOL_HPP__

/**
 * @file quic_protocol.hpp
 * @brief QUIC v1 协议核心编解码
 *
 * 实现 QUIC v1 的变量长度整数、长/短首部包、各类帧以及传输参数的线格式编解码。
 */

#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/memory/byte_reader.hpp"
#include "NeForce/core/string/string_view.hpp"
#include "NeForce/core/time/duration.hpp"
#include "NeForce/core/utility/byte_size.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct quic_protocol_exception
 * @extends value_exception
 * @brief QUIC 协议线格式错误异常
 *
 * 当输入字节流被截断、长度字段非法、取值越界或参数重复时抛出。
 */
NEFORCE_ERROR_BUILD_FINAL_CLASS(quic_protocol_exception, value_exception, "QUIC Protocol Error.")

/** @} */ // Exceptions

NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @defgroup QUIC QUIC
 * @brief QUIC v1 协议线格式编解码
 *
 * 覆盖变量长度整数、包格式、传输参数与帧格式，并包含可选 DATAGRAM 帧。
 * @{
 */

/**
 * @brief QUIC v1 版本号
 */
NEFORCE_INLINE17 constexpr uint32_t quic_version_1 = 0x00000001U;

/**
 * @brief 版本协商使用的版本号
 */
NEFORCE_INLINE17 constexpr uint32_t quic_version_negotiation = 0x00000000U;

/**
 * @brief 变量长度整数可表示的最大值
 */
NEFORCE_INLINE17 constexpr size_t quic_varint_max = 4611686018427387903;

/**
 * @brief 连接 ID 的最大长度
 */
NEFORCE_INLINE17 constexpr size_t quic_max_connection_id_length = 20;

/**
 * @brief 客户端 Initial 数据报的最小 UDP 负载大小
 */
NEFORCE_INLINE17 constexpr size_t quic_min_initial_udp_payload_size = 1200;

/**
 * @brief 无状态重置令牌长度
 */
NEFORCE_INLINE17 constexpr size_t quic_stateless_reset_token_size = 16;

/**
 * @brief Retry 包完整性标签长度
 */
NEFORCE_INLINE17 constexpr size_t quic_retry_integrity_tag_size = 16;

/**
 * @brief max_ack_delay 传输参数的合法上限
 */
NEFORCE_INLINE17 constexpr milliseconds quic_max_ack_delay = 16384U;

/**
 * @brief ack_delay_exponent 传输参数的合法上限
 */
NEFORCE_INLINE17 constexpr uint64_t quic_max_ack_delay_exponent = 20;

/**
 * @brief max_udp_payload_size 传输参数的默认值
 */
NEFORCE_INLINE17 constexpr uint64_t quic_default_max_udp_payload_size = 65527;

/**
 * @brief ack_delay_exponent 传输参数的默认值
 */
NEFORCE_INLINE17 constexpr uint64_t quic_default_ack_delay_exponent = 3;

/**
 * @brief max_ack_delay 传输参数的默认值
 */
NEFORCE_INLINE17 constexpr milliseconds quic_default_max_ack_delay = 25;

/**
 * @brief active_connection_id_limit 传输参数的默认值与最小值
 */
NEFORCE_INLINE17 constexpr uint64_t quic_default_active_connection_id_limit = 2;

/**
 * @brief 流数量上限的合法最大值
 */
NEFORCE_INLINE17 constexpr uint64_t quic_max_stream_count = (1ULL << 60);


/**
 * @enum quic_long_packet_type
 * @brief 长首部包类型
 */
enum class quic_long_packet_type : uint8_t {
    initial = 0x0,   ///< Initial 包（类型位 0b00）
    zero_rtt = 0x1,  ///< 0-RTT 包（类型位 0b01）
    handshake = 0x2, ///< Handshake 包（类型位 0b10）
    retry = 0x3      ///< Retry 包（类型位 0b11）
};

/**
 * @enum quic_frame_type
 * @brief QUIC 帧类型
 */
enum class quic_frame_type : uint8_t {
    padding = 0x00,                      ///< PADDING 填充帧
    ping = 0x01,                         ///< PING 活性检测帧
    ack = 0x02,                          ///< ACK 确认帧
    ack_ecn = 0x03,                      ///< 带 ECN 计数的 ACK 确认帧
    reset_stream = 0x04,                 ///< RESET_STREAM 流重置帧
    stop_sending = 0x05,                 ///< STOP_SENDING 停止发送帧
    crypto = 0x06,                       ///< CRYPTO 加密握手数据帧
    new_token = 0x07,                    ///< NEW_TOKEN 地址验证令牌帧
    stream = 0x08,                       ///< STREAM 流数据帧
    max_data = 0x10,                     ///< MAX_DATA 连接级流控上限帧
    max_stream_data = 0x11,              ///< MAX_STREAM_DATA 流级流控上限帧
    max_streams_bidi = 0x12,             ///< MAX_STREAMS 双向流数量上限帧
    max_streams_uni = 0x13,              ///< MAX_STREAMS 单向流数量上限帧
    data_blocked = 0x14,                 ///< DATA_BLOCKED 连接级流控阻塞帧
    stream_data_blocked = 0x15,          ///< STREAM_DATA_BLOCKED 流级流控阻塞帧
    streams_blocked_bidi = 0x16,         ///< STREAMS_BLOCKED 双向流数量阻塞帧
    streams_blocked_uni = 0x17,          ///< STREAMS_BLOCKED 单向流数量阻塞帧
    new_connection_id = 0x18,            ///< NEW_CONNECTION_ID 新连接 ID 帧
    retire_connection_id = 0x19,         ///< RETIRE_CONNECTION_ID 退休连接 ID 帧
    path_challenge = 0x1a,               ///< PATH_CHALLENGE 路径验证帧
    path_response = 0x1b,                ///< PATH_RESPONSE 路径验证响应帧
    connection_close_transport = 0x1c,   ///< CONNECTION_CLOSE 传输层错误帧
    connection_close_application = 0x1d, ///< CONNECTION_CLOSE 应用层错误帧
    handshake_done = 0x1e,               ///< HANDSHAKE_DONE 握手完成帧
    datagram = 0x30,                     ///< DATAGRAM 帧
    datagram_with_length = 0x31,         ///< DATAGRAM 帧
    unknown = 0xff                       ///< 未知帧类型
};

/**
 * @struct quic_ack_range
 * @brief 一个已确认的连续包号区间
 */
struct quic_ack_range {
    uint64_t smallest = 0; ///< 区间的最小包号
    uint64_t largest = 0;  ///< 区间的最大包号
};


/**
 * @struct quic_frame
 * @brief QUIC 帧
 */
struct quic_frame {
    quic_frame_type type = quic_frame_type::padding; ///< 帧类型
    uint64_t raw_type = 0;                           ///< 未知帧的原始类型值
    uint64_t padding_count = 1;                      ///< PADDING 帧的连续填充字节数

    uint64_t largest_acknowledged = 0; ///< ACK 帧的最大已确认包号
    uint64_t ack_delay = 0;            ///< ACK 帧的确认延迟
    vector<quic_ack_range> ack_ranges; ///< ACK 帧的已确认区间，空表示仅确认最大包号；解码结果至少含一个区间
    uint64_t ect0 = 0;                 ///< ACK_ECN 帧的 ECT(0) 计数
    uint64_t ect1 = 0;                 ///< ACK_ECN 帧的 ECT(1) 计数
    uint64_t ce = 0;                   ///< ACK_ECN 帧的 CE 计数

    uint64_t stream_id = 0;  ///< STREAM/RESET_STREAM/STOP_SENDING/STREAM_DATA_BLOCKED 的流 ID
    byte_size offset;        ///< STREAM/CRYPTO 帧的数据偏移
    bool fin = false;        ///< STREAM 帧是否携带 FIN 标志
    bool has_offset = false; ///< STREAM 帧是否携带 OFF 标志
    bool has_length = false; ///< STREAM 帧是否携带 LEN 标志
    byte_vector data;        ///< STREAM/CRYPTO/NEW_TOKEN/PATH_CHALLENGE/PATH_RESPONSE/DATAGRAM 负载

    uint64_t application_error_code = 0; ///< RESET_STREAM/STOP_SENDING 的应用错误码
    byte_size final_size;                ///< RESET_STREAM 的最终流大小
    uint64_t error_code = 0;             ///< CONNECTION_CLOSE 的错误码
    uint64_t closing_frame_type = 0;     ///< CONNECTION_CLOSE 触发错误的帧类型
    byte_vector reason_phrase;           ///< CONNECTION_CLOSE 的原因短语

    uint64_t maximum_data = 0;        ///< MAX_DATA 的连接级流控上限
    uint64_t maximum_stream_data = 0; ///< MAX_STREAM_DATA 的流级流控上限
    uint64_t maximum_streams = 0;     ///< MAX_STREAMS 的流数量上限
    uint64_t data_limit = 0;          ///< DATA_BLOCKED 报告的数据量上限
    uint64_t stream_data_limit = 0;   ///< STREAM_DATA_BLOCKED 报告的流数据量上限
    uint64_t streams_limit = 0;       ///< STREAMS_BLOCKED 报告的流数量上限

    uint64_t sequence_number = 0;      ///< NEW_CONNECTION_ID/RETIRE_CONNECTION_ID 的序列号
    uint64_t retire_prior_to = 0;      ///< NEW_CONNECTION_ID 的 retire_prior_to 阈值
    byte_vector connection_id;         ///< NEW_CONNECTION_ID 携带的连接 ID
    byte_vector stateless_reset_token; ///< NEW_CONNECTION_ID 携带的无状态重置令牌
};

/**
 * @struct quic_long_header
 * @brief QUIC 长首部
 */
struct quic_long_header {
    quic_long_packet_type type = quic_long_packet_type::initial; ///< 长首部包类型
    uint32_t version = quic_version_1;                           ///< QUIC 版本号
    byte_vector destination_connection_id;                       ///< 目标连接 ID，Retry 中为原始目标连接 ID
    byte_vector source_connection_id;                            ///< 源连接 ID
    byte_vector token;                                           ///< Initial 包的令牌，其他类型为空
    uint64_t length = 0;                                         ///< Length 字段原值，Retry 为 0
    size_t packet_number_length = 1;                             ///< 包号长度
    uint64_t packet_number = 0;                                  ///< 编码时为完整包号，解码时为截断包号
    bool fixed_bit = true;                                       ///< 固定位，正常包为 true
    uint8_t reserved_bits = 0;                                   ///< 保留位，发送方必须置 0
    byte_vector retry_token;                                     ///< Retry 包的地址验证令牌
    byte_vector retry_integrity_tag;                             ///< Retry 包完整性标签
};

/**
 * @struct quic_short_header
 * @brief QUIC 短首部
 */
struct quic_short_header {
    bool fixed_bit = true;                 ///< 固定位（首字节 0x40），正常包为 true
    bool spin_bit = false;                 ///< 自旋位（首字节 0x20）
    bool key_phase = false;                ///< 密钥阶段位（首字节 0x04）
    uint8_t reserved_bits = 0;             ///< 保留位（首字节 0x18），发送方必须置 0
    size_t packet_number_length = 1;       ///< 包号长度
    uint64_t packet_number = 0;            ///< 编码时为完整包号，解码时为截断包号
    byte_vector destination_connection_id; ///< 目标连接 ID
};

/**
 * @struct quic_preferred_address
 * @brief 传输参数 preferred_address 的内容
 */
struct quic_preferred_address {
    byte_vector ipv4_address;          ///< 4 字节 IPv4 地址，空表示全零
    uint16_t ipv4_port = 0;            ///< IPv4 端口
    byte_vector ipv6_address;          ///< 16 字节 IPv6 地址，空表示全零
    uint16_t ipv6_port = 0;            ///< IPv6 端口
    byte_vector connection_id;         ///< 首选地址对应的连接 ID
    byte_vector stateless_reset_token; ///< 16 字节无状态重置令牌
};

/**
 * @struct quic_transport_parameter_extension
 * @brief 未识别的传输参数 TLV
 */
struct quic_transport_parameter_extension {
    uint64_t id = 0;   ///< 参数标识符
    byte_vector value; ///< 参数字节值
};

/**
 * @struct quic_transport_parameters
 * @brief QUIC 传输参数
 */
struct quic_transport_parameters {
    byte_vector original_destination_connection_id;                    ///< 0x00 原始目标连接 ID
    milliseconds max_idle_timeout = 0;                                 ///< 0x01 最大空闲超时
    byte_vector stateless_reset_token;                                 ///< 0x02 无状态重置令牌
    uint64_t max_udp_payload_size = quic_default_max_udp_payload_size; ///< 0x03 最大 UDP 负载大小
    uint64_t initial_max_data = 0;                                     ///< 0x04 初始连接级流控窗口
    uint64_t initial_max_stream_data_bidi_local = 0;                   ///< 0x05 本地发起的双向流初始窗口
    uint64_t initial_max_stream_data_bidi_remote = 0;                  ///< 0x06 远端发起的双向流初始窗口
    uint64_t initial_max_stream_data_uni = 0;                          ///< 0x07 单向流初始窗口
    uint64_t initial_max_streams_bidi = 0;                             ///< 0x08 初始双向流数量上限
    uint64_t initial_max_streams_uni = 0;                              ///< 0x09 初始单向流数量上限
    uint64_t ack_delay_exponent = quic_default_ack_delay_exponent;     ///< 0x0a ACK 延迟指数
    milliseconds max_ack_delay = quic_default_max_ack_delay;           ///< 0x0b 最大 ACK 延迟
    bool disable_active_migration = false;                             ///< 0x0c 是否禁用主动迁移
    bool has_preferred_address = false;                                ///< 是否携带 0x0d preferred_address
    quic_preferred_address preferred_address;                          ///< 0x0d 首选地址内容

    uint64_t active_connection_id_limit = quic_default_active_connection_id_limit; ///< 0x0e 活动连接 ID 数量上限
    byte_vector initial_source_connection_id;                                      ///< 0x0f 初始源连接 ID
    byte_vector retry_source_connection_id;                                        ///< 0x10 Retry 源连接 ID
    vector<quic_transport_parameter_extension> extensions;                         ///< 未识别的扩展参数
};


/**
 * @brief 计算变量长度整数的最小编码长度
 * @param value 要编码的整数
 * @return 编码长度，取值为 1、2、4 或 8
 * @throws quic_protocol_exception value 超过 quic_varint_max 时抛出
 */
NEFORCE_NODISCARD NEFORCE_API size_t quic_varint_encoded_size(uint64_t value);

/**
 * @brief 将变量长度整数编码为字节串
 * @param value 要编码的整数
 * @return 大端序编码的字节串
 * @throws quic_protocol_exception value 超过 quic_varint_max 时抛出
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_varint_encode(uint64_t value);

/**
 * @brief 将变量长度整数追加到字节串末尾
 * @param out 目标字节串
 * @param value 要编码的整数
 * @throws quic_protocol_exception value 超过 quic_varint_max 时抛出
 */
NEFORCE_API void quic_varint_encode(byte_vector& out, uint64_t value);

/**
 * @brief 从字节读取器读取一个变量长度整数
 * @param cursor 字节读取器，成功时前进相应字节数
 * @return 成功返回整数值，剩余字节不足一个完整 varint 时返回 none
 */
NEFORCE_NODISCARD NEFORCE_API optional<uint64_t> quic_varint_decode(byte_reader& cursor);

/**
 * @brief 从字节视图的指定偏移读取一个变量长度整数
 * @param data 字节视图
 * @param offset 读取偏移，成功时前进相应字节数
 * @return 成功返回整数值，数据被截断时返回 none
 */
NEFORCE_NODISCARD NEFORCE_API optional<uint64_t> quic_varint_decode(const_byte_view data, size_t& offset);

/**
 * @brief 计算编码指定包号所需的最小字节数
 * @param packet_number 要发送的完整包号
 * @param largest_acknowledged 对端已确认的最大包号，没有任何已确认包时传 none
 * @return 包号长度，取值为 1..4
 * @throws quic_protocol_exception packet_number 小于 largest_acknowledged 时抛出
 */
NEFORCE_NODISCARD NEFORCE_API size_t quic_packet_number_length(uint64_t packet_number,
                                                               optional<uint64_t> largest_acknowledged = none);

/**
 * @brief 从截断包号还原完整包号
 * @param largest_acknowledged 本端收到的最大包号
 * @param truncated_packet_number 报文中的截断包号
 * @param packet_number_length 包号长度（1..4）
 * @return 还原后的完整包号
 * @throws quic_protocol_exception packet_number_length 不在 1..4 范围内时抛出
 */
NEFORCE_NODISCARD NEFORCE_API uint64_t quic_decode_packet_number(uint64_t largest_acknowledged,
                                                                 uint64_t truncated_packet_number,
                                                                 size_t packet_number_length);

/**
 * @brief 将包号编码为指定长度的字节串
 * @param packet_number 完整包号，仅低 packet_number_length * 8 位被写出
 * @param packet_number_length 包号长度（1..4）
 * @return 大端序编码的字节串
 * @throws quic_protocol_exception packet_number_length 不在 1..4 范围内时抛出
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_encode_packet_number(uint64_t packet_number,
                                                                    size_t packet_number_length);

/**
 * @brief 将包号追加到字节串末尾
 * @param out 目标字节串
 * @param packet_number 完整包号
 * @param packet_number_length 包号长度（1..4）
 * @throws quic_protocol_exception packet_number_length 不在 1..4 范围内时抛出
 */
NEFORCE_API void quic_encode_packet_number(byte_vector& out, uint64_t packet_number, size_t packet_number_length);

/**
 * @brief 编码 QUIC 长首部
 * @param header 长首部内容
 * @param payload_length 包号之后的负载字节数，用于计算 Length 字段
 * @return 编码后的首部字节串（包含包号，不包含负载）
 * @throws quic_protocol_exception 连接 ID 超过 20 字节、包号长度非法、
 *         Length 超过 varint 上限或 Retry 完整性标签长度非法时抛出
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_encode_long_header(const quic_long_header& header,
                                                                  size_t payload_length = 0);

/**
 * @brief 编码 QUIC 短首部
 * @param header 短首部内容
 * @return 编码后的首部字节串
 * @throws quic_protocol_exception 连接 ID 超过 20 字节或包号长度非法时抛出
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_encode_short_header(const quic_short_header& header);

/**
 * @brief 解码 QUIC 长首部
 * @param cursor 指向数据报起始位置的字节读取器，成功时停在负载起始位置
 * @return 解码后的长首部
 * @throws quic_protocol_exception 首字节不是长首部、连接 ID 超过 20 字节、
 *         Length 字段小于包号长度或数据被截断时抛出
 */
NEFORCE_NODISCARD NEFORCE_API quic_long_header quic_decode_long_header(byte_reader& cursor);

/**
 * @brief 解码 QUIC 短首部
 * @param cursor 指向数据报起始位置的字节读取器，成功时停在负载起始位置
 * @param destination_connection_id_length 目标连接 ID 长度
 * @return 解码后的短首部
 * @throws quic_protocol_exception 首字节是长首部、连接 ID 超过 20 字节或数据被截断时抛出
 */
NEFORCE_NODISCARD NEFORCE_API quic_short_header quic_decode_short_header(byte_reader& cursor,
                                                                         size_t destination_connection_id_length = 8);

/**
 * @brief 编码一个 QUIC 帧
 * @param frame 帧内容
 * @return 编码后的字节串
 * @throws quic_protocol_exception 帧字段非法时抛出
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_encode_frame(const quic_frame& frame);

/**
 * @brief 将一个 QUIC 帧追加到字节串末尾
 * @param out 目标字节串
 * @param frame 帧内容
 * @throws quic_protocol_exception 帧字段非法时抛出
 */
NEFORCE_API void quic_encode_frame(byte_vector& out, const quic_frame& frame);

/**
 * @brief 从字节读取器解码一个 QUIC 帧
 * @param cursor 字节读取器，成功时前进到该帧之后
 * @return 解码后的帧
 * @throws quic_protocol_exception 帧字段非法或数据被截断时抛出
 */
NEFORCE_NODISCARD NEFORCE_API quic_frame quic_decode_frame(byte_reader& cursor);

/**
 * @brief 解码一段连续帧
 * @param payload 帧字节串
 * @return 解码出的帧列表
 * @throws quic_protocol_exception 任一帧非法或数据被截断时抛出
 */
NEFORCE_NODISCARD NEFORCE_API vector<quic_frame> quic_decode_frames(const_byte_view payload);

/**
 * @brief 获取帧类型的可读名称
 * @param type 帧类型
 * @return 字符串视图
 */
NEFORCE_NODISCARD NEFORCE_API string_view quic_frame_type_name(quic_frame_type type) noexcept;

/**
 * @brief 编码传输参数
 * @param parameters 传输参数内容
 * @return TLV 序列
 * @throws quic_protocol_exception 参数取值非法、连接 ID 超过 20 字节、
 *         令牌长度不是 16 字节或扩展参数与已知参数重复时抛出
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_encode_transport_parameters(const quic_transport_parameters& parameters);

/**
 * @brief 解码传输参数
 * @param data TLV 序列
 * @return 解析后的传输参数，未出现的参数保持 RFC 9000 §18.2 的默认值
 * @throws quic_protocol_exception 参数重复、取值非法、连接 ID/令牌长度非法
 *         或数据被截断时抛出
 */
NEFORCE_NODISCARD NEFORCE_API quic_transport_parameters quic_decode_transport_parameters(const_byte_view data);


/**
 * @struct quic_version_negotiation_packet
 * @brief QUIC Version Negotiation 包
 */
struct NEFORCE_API quic_version_negotiation_packet {
    byte_vector destination_connection_id; ///< 目标连接 ID，0..20 字节
    byte_vector source_connection_id;      ///< 源连接 ID，0..20 字节
    vector<uint32_t> supported_versions;   ///< 服务端支持的版本列表
};

/**
 * @brief 编码 Version Negotiation 包
 * @param packet 包内容
 * @return 完整 UDP 负载
 * @throws quic_protocol_exception 连接 ID 超过 20 字节或版本列表为空时抛出
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector
quic_encode_version_negotiation(const quic_version_negotiation_packet& packet);

/**
 * @brief 解码 Version Negotiation 包
 * @param data 完整 UDP 负载
 * @return 解析结果
 * @throws quic_protocol_exception 首字节、版本号、连接 ID 或版本列表非法时抛出
 */
NEFORCE_NODISCARD NEFORCE_API quic_version_negotiation_packet quic_decode_version_negotiation(const_byte_view data);

/** @} */ // QUIC

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_QUIC_PROTOCOL_HPP__
