#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_CONNECTION_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_CONNECTION_HPP__

/**
 * @file quic_connection.hpp
 * @brief QUIC 连接、流状态与流控
 *
 * 负责流 ID 分配、流状态机、双向/单向流数据重组、连接级与流级流控、
 * MAX_DATA/MAX_STREAMS 更新以及包号空间的 ACK 跟踪。
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/network/http/http3/quic_protocol.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @enum quic_endpoint_role
 * @brief QUIC 端点角色
 */
enum class quic_endpoint_role : uint8_t {
    client = 0, ///< 客户端
    server = 1  ///< 服务端
};

/**
 * @enum quic_stream_state
 * @brief QUIC 流状态
 */
enum class quic_stream_state : uint8_t {
    idle = 0,               ///< 未创建
    open = 1,               ///< 打开
    half_closed_local = 2,  ///< 本端已发送 FIN
    half_closed_remote = 3, ///< 对端已发送 FIN
    closed = 4              ///< 双向关闭
};

/**
 * @enum quic_connection_error
 * @brief QUIC 连接/流状态错误
 */
enum class quic_connection_error : uint8_t {
    none = 0,
    stream_limit = 1,            ///< 超过 MAX_STREAMS
    stream_flow_control = 2,     ///< 超过流级流控
    connection_flow_control = 3, ///< 超过连接级流控
    invalid_stream = 4,          ///< 流 ID 方向/角色非法
    stream_state = 5,            ///< 流状态不允许该操作
    final_size = 6,              ///< FINAL_SIZE 与已接收数据冲突
    frame_error = 7              ///< 帧字段非法
};

/**
 * @enum quic_packet_space
 * @brief QUIC 包号空间
 */
enum class quic_packet_space : uint8_t {
    initial = 0,    ///< Initial
    handshake = 1,  ///< Handshake
    application = 2 ///< 0-RTT/1-RTT
};

/**
 * @class quic_ack_tracker
 * @brief ACK 区间跟踪
 */
class NEFORCE_API quic_ack_tracker {
private:
    vector<quic_ack_range> ranges_;
    vector<uint64_t> received_;
    uint64_t largest_ = 0;
    bool has_packet_ = false;

public:
    /**
     * @brief 记录收到一个包号
     * @param packet_number 包号
     */
    void receive(uint64_t packet_number);

    /**
     * @brief 生成 ACK 帧
     * @return ACK 帧，未收到任何包时 type 为 ack 且区间为空
     */
    NEFORCE_NODISCARD quic_frame make_ack() const;

    NEFORCE_NODISCARD bool empty() const noexcept { return !has_packet_; }
    NEFORCE_NODISCARD uint64_t largest_received() const noexcept { return largest_; }
    NEFORCE_NODISCARD const vector<quic_ack_range>& ranges() const noexcept { return ranges_; }
};

/**
 * @struct quic_stream
 * @brief QUIC 流状态与流控记账
 */
struct NEFORCE_API quic_stream {
    uint64_t stream_id = 0;                            ///< 流 ID
    quic_stream_state state = quic_stream_state::idle; ///< 流状态
    bool bidirectional = false;                        ///< 是否双向流
    bool locally_initiated = false;                    ///< 是否本端发起

    byte_size send_offset;         ///< 已发送字节数
    byte_size receive_offset;      ///< 已连续交付字节数
    byte_size final_size;          ///< 最终字节数
    bool final_size_known = false; ///< 是否已收到 FIN/RESET

    byte_size max_send_data;                                          ///< 对端允许的本端发送上限
    byte_size max_receive_data;                                       ///< 本端允许的对端发送上限
    byte_size total_sent;                                             ///< 本流累计发送
    byte_size total_received;                                         ///< 本流累计接收
    bool fin_sent = false;                                            ///< 本端已发送 FIN
    bool fin_received = false;                                        ///< 对端已发送 FIN
    byte_vector buffered_data;                                        ///< 已连续到达、等待应用读取的数据
    flat_unordered_map<byte_size, byte_vector> out_of_order_segments; ///< 乱序段缓存
};


/**
 * @class quic_connection
 * @brief 传输无关的 QUIC 连接状态机
 */
class NEFORCE_API quic_connection {
public:
    /**
     * @brief 构造连接
     * @param role 端点角色
     * @param initial_max_data 本端允许的对端连接级发送上限
     * @param initial_max_stream_data 本端允许的对端流级发送上限
     * @param initial_max_streams 本端允许的对端流数量上限
     */
    explicit quic_connection(quic_endpoint_role role, byte_size initial_max_data = 1_MB,
                             byte_size initial_max_stream_data = 256_KB, uint64_t initial_max_streams = 100);

    /**
     * @brief 打开本端发起的流
     * @param bidirectional 是否双向流
     * @param stream_id 输出流 ID
     * @param error 输出错误
     * @return 成功返回 true
     */
    bool open_stream(bool bidirectional, uint64_t& stream_id, quic_connection_error& error);

    /**
     * @brief 接收 STREAM 帧
     * @param frame 帧
     * @param error 输出错误
     * @return 成功返回 true
     */
    bool receive_stream(const quic_frame& frame, quic_connection_error& error);

    /**
     * @brief 读取已连续到达的流数据
     * @param stream_id 流 ID
     * @param output 输出数据
     * @param fin 输出是否已收到 FIN
     * @param error 输出错误
     * @return 有数据或 FIN 返回 true
     */
    bool read_stream(uint64_t stream_id, byte_vector& output, bool& fin, quic_connection_error& error);

    /**
     * @brief 生成 STREAM 帧并推进发送偏移
     * @param stream_id 流 ID
     * @param data 数据
     * @param len 长度
     * @param fin 是否 FIN
     * @param frame 输出帧
     * @param error 输出错误
     * @return 成功返回 true
     */
    bool send_stream(uint64_t stream_id, const byte_t* data, size_t len, bool fin, quic_frame& frame,
                     quic_connection_error& error);

    /**
     * @brief 接收 MAX_DATA 帧
     * @param maximum 新上限
     * @return 合法返回 true
     */
    bool receive_max_data(byte_size maximum) noexcept;

    /**
     * @brief 接收 MAX_STREAM_DATA 帧
     * @param stream_id 流 ID
     * @param maximum 新上限
     * @param error 输出错误
     * @return 合法返回 true
     */
    bool receive_max_stream_data(uint64_t stream_id, byte_size maximum, quic_connection_error& error);

    /**
     * @brief 接收 MAX_STREAMS 帧
     * @param bidirectional 是否双向流
     * @param maximum 新上限
     * @return 合法返回 true
     */
    bool receive_max_streams(bool bidirectional, uint64_t maximum) noexcept;

    /**
     * @brief 接收 RESET_STREAM 帧
     * @param frame 帧
     * @param error 输出错误
     * @return 成功返回 true
     */
    bool receive_reset_stream(const quic_frame& frame, quic_connection_error& error);

    /**
     * @brief 记录收到包号
     * @param space 包号空间
     * @param packet_number 包号
     */
    void on_packet_received(quic_packet_space space, uint64_t packet_number);

    /**
     * @brief 生成指定空间的 ACK 帧
     * @param space 包号空间
     * @return ACK 帧
     */
    NEFORCE_NODISCARD quic_frame make_ack(quic_packet_space space) const;

    NEFORCE_NODISCARD const quic_stream* find_stream(uint64_t stream_id) const noexcept;
    NEFORCE_NODISCARD quic_stream* find_stream(uint64_t stream_id) noexcept;

    NEFORCE_NODISCARD byte_size max_data_local() const noexcept { return max_data_local_; }
    NEFORCE_NODISCARD byte_size max_data_remote() const noexcept { return max_data_remote_; }
    NEFORCE_NODISCARD byte_size total_received() const noexcept { return total_received_; }
    NEFORCE_NODISCARD byte_size total_sent() const noexcept { return total_sent_; }
    NEFORCE_NODISCARD quic_endpoint_role role() const noexcept { return role_; }
    NEFORCE_NODISCARD size_t open_stream_count() const noexcept { return streams_.size(); }

private:
    quic_endpoint_role role_;
    byte_size max_data_local_;
    byte_size max_data_remote_;
    byte_size max_stream_data_local_;
    byte_size max_stream_data_remote_;
    uint64_t max_streams_local_;
    uint64_t max_streams_bidi_remote_ = 0;
    uint64_t max_streams_uni_remote_ = 0;
    uint64_t next_bidi_ = 0;
    uint64_t next_uni_ = 0;
    byte_size total_received_;
    byte_size total_sent_;
    flat_unordered_map<uint64_t, quic_stream> streams_;
    quic_ack_tracker ack_initial_;
    quic_ack_tracker ack_handshake_;
    quic_ack_tracker ack_application_;

    NEFORCE_NODISCARD uint64_t next_stream_id(bool bidirectional) const noexcept;
    NEFORCE_NODISCARD quic_ack_tracker& ack_for(quic_packet_space space) noexcept;
    NEFORCE_NODISCARD const quic_ack_tracker& ack_for(quic_packet_space space) const noexcept;
    quic_stream* ensure_stream(uint64_t stream_id, quic_connection_error& error);
    NEFORCE_NODISCARD bool is_local_stream(uint64_t stream_id) const noexcept;
    NEFORCE_NODISCARD bool is_bidirectional_stream(uint64_t stream_id) const noexcept;
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_QUIC_CONNECTION_HPP__
