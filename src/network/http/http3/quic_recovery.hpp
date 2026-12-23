#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_RECOVERY_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_RECOVERY_HPP__
#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/time/duration.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @struct quic_rtt_estimator
 * @brief RTT 估计
 */
struct NEFORCE_API quic_rtt_estimator {
    milliseconds latest_rtt = 0;   ///< 最新 RTT
    milliseconds smoothed_rtt = 0; ///< 平滑 RTT
    milliseconds rttvar = 0;       ///< RTT 方差
    milliseconds min_rtt = 0;      ///< 最小 RTT
    bool initialized = false;      ///< 是否已有样本

    /**
     * @brief 加入 RTT 样本
     * @param sample 未校正的往返时间
     */
    void update(milliseconds sample) noexcept;

    /**
     * @brief 加入按 ACK 延迟校正后的 RTT 样本
     * @param sample 未校正的往返时间
     * @param ack_delay 对端在 ACK 帧中报告的延迟
     */
    void update(milliseconds sample, milliseconds ack_delay) noexcept;

    /**
     * @brief 计算 PTO
     * @param max_ack_delay 最大 ACK 延迟
     * @return PTO 微秒
     */
    NEFORCE_NODISCARD milliseconds pto(milliseconds max_ack_delay = milliseconds{0}) const noexcept;
};

/**
 * @struct quic_congestion_control
 * @brief NewReno 拥塞控制
 */
struct NEFORCE_API quic_congestion_control {
    uint64_t max_datagram_size = 1200;   ///< 最大数据报
    uint64_t cwnd = 12000;               ///< 拥塞窗口
    uint64_t ssthresh = 0xFFFFFFFFU;     ///< 慢启动阈值
    uint64_t bytes_in_flight = 0;        ///< 在途字节
    bool in_recovery = false;            ///< 是否处于恢复期
    milliseconds recovery_start_time{0}; ///< 最近一次进入恢复期的时间

    /**
     * @brief 可以发送的字节数
     * @return cwnd bytes_in_flight
     */
    NEFORCE_NODISCARD uint64_t available() const noexcept;

    /**
     * @brief 记录发送
     * @param bytes 字节数
     * @return 是否允许发送
     */
    bool on_packet_sent(uint64_t bytes) noexcept;

    /**
     * @brief ACK 确认
     * @param bytes 被确认字节
     */
    void on_packet_acked(uint64_t bytes) noexcept;

    /**
     * @brief ACK 确认并检查是否退出恢复期
     * @param bytes 被确认字节
     * @param sent_time 被确认包的发送时刻
     * @param now 当前时刻
     */
    void on_packet_acked(uint64_t bytes, milliseconds sent_time, milliseconds now) noexcept;

    /**
     * @brief 检测到丢包
     * @param bytes 丢失字节
     */
    void on_packet_lost(uint64_t bytes) noexcept;

    /**
     * @brief 检测到丢包并记录恢复期起点
     * @param bytes 丢失字节
     * @param now 当前时刻
     */
    void on_packet_lost(uint64_t bytes, milliseconds now) noexcept;

    /**
     * @brief 进入恢复期
     */
    void on_recovery_start() noexcept;

    /**
     * @brief 进入恢复期并记录起点
     * @param now 当前时刻
     */
    void on_recovery_start(milliseconds now) noexcept;

    /**
     * @brief 检测到持续拥塞，将拥塞窗口折叠到最小值
     * @param now 当前时刻
     */
    void on_persistent_congestion(milliseconds now) noexcept;
};

/**
 * @struct quic_sent_packet
 * @brief 已发送包记录
 */
struct NEFORCE_API quic_sent_packet {
    uint64_t packet_number = 0; ///< 包号
    milliseconds sent_time = 0; ///< 发送时间
    uint64_t size = 0;          ///< 包大小
    bool ack_eliciting = true;  ///< 是否触发 ACK
    bool in_flight = true;      ///< 是否计入在途
};


/**
 * @struct quic_ack_range
 * @brief 已确认包号区间
 */
struct quic_ack_range;

/**
 * @class quic_loss_detector
 * @brief 基于包号与时间的丢包检测
 */
class NEFORCE_API quic_loss_detector {
public:
    quic_rtt_estimator rtt;
    uint64_t packet_threshold = 3;
    uint64_t time_threshold_multiplier = 9;

    /**
     * @brief 记录发送包
     * @param packet 包记录
     */
    void on_packet_sent(const quic_sent_packet& packet);

    /**
     * @brief 处理 ACK
     * @param largest_acked 最大确认包号
     * @param now 当前时间
     * @param acked_bytes 输出被确认字节
     */
    void on_ack(uint64_t largest_acked, milliseconds now, uint64_t& acked_bytes);

    /**
     * @brief 处理带区间的 ACK，仅确认区间内的包
     * @param ranges 已确认包号区间
     * @param now 当前时间
     * @param ack_delay 对端报告的 ACK 延迟
     * @param acked_bytes 输出被确认字节
     */
    void on_ack(const vector<quic_ack_range>& ranges, milliseconds now, milliseconds ack_delay, uint64_t& acked_bytes);

    /**
     * @brief 检测丢包
     * @param now 当前时间
     * @param lost 输出丢失包
     * @return 丢失字节数
     */
    uint64_t detect_lost(milliseconds now, vector<quic_sent_packet>& lost);

    /**
     * @brief 计算 PTO
     * @param max_ack_delay 最大 ACK 延迟
     * @return PTO 微秒
     */
    NEFORCE_NODISCARD milliseconds pto(milliseconds max_ack_delay = milliseconds{0}) const noexcept;

    NEFORCE_NODISCARD size_t in_flight_packets() const noexcept { return sent_.size(); }

private:
    flat_unordered_map<uint64_t, quic_sent_packet> sent_;
    uint64_t largest_acked_ = 0;
    bool has_acked_ = false;
    milliseconds recovery_start_time_{0};
};


/**
 * @enum quic_path_state
 * @brief 连接迁移路径状态
 */
enum class quic_path_state : uint8_t {
    validating = 0, ///< 路径验证中
    validated = 1,  ///< 已验证
    failed = 2      ///< 验证失败
};

/**
 * @class quic_path_manager
 * @brief 路径验证与连接迁移状态
 */
class NEFORCE_API quic_path_manager {
public:
    /**
     * @brief 开始验证新路径
     * @param path_id 路径标识
     * @param challenge 8 字节 PATH_CHALLENGE
     * @return 成功返回 true
     */
    bool begin_validation(uint64_t path_id, const byte_t challenge[8]);

    /**
     * @brief 处理 PATH_RESPONSE
     * @param path_id 路径标识
     * @param response 8 字节响应
     * @return 匹配且验证成功返回 true
     */
    bool on_path_response(uint64_t path_id, const byte_t response[8]);

    /**
     * @brief 迁移到已验证路径
     * @param path_id 路径标识
     * @return 成功返回 true
     */
    bool migrate(uint64_t path_id);

    NEFORCE_NODISCARD uint64_t active_path() const noexcept { return active_path_; }
    NEFORCE_NODISCARD quic_path_state state(uint64_t path_id) const noexcept;

private:
    struct path {
        quic_path_state state = quic_path_state::validating;
        byte_t challenge[8] = {};
    };
    flat_unordered_map<uint64_t, path> paths_;
    uint64_t active_path_ = 0;
};

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
