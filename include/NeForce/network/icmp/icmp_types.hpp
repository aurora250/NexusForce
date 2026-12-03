#ifndef NEFORCE_NETWORK_ICMP_ICMP_TYPES_HPP__
#define NEFORCE_NETWORK_ICMP_ICMP_TYPES_HPP__

/**
 * @file icmp_types.hpp
 * @brief ICMP Ping/Traceroute 公共结果与配置类型
 */

#include "NeForce/core/time/clocks.hpp"
#include "NeForce/network/icmp/icmp_message.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_ICMP__

/**
 * @addtogroup ICMP ICMP
 * @{
 */

/**
 * @enum icmp_status
 * @brief ICMP 探测结果状态
 */
enum class icmp_status : uint8_t {
    success = 0,           ///< 收到目标 Echo Reply
    timeout = 1,           ///< 超时
    unreachable = 2,       ///< Destination Unreachable
    ttl_exceeded = 3,      ///< Time Exceeded Code 0
    parameter_problem = 4, ///< Parameter Problem
    checksum_error = 5,    ///< 收到校验和错误报文
    invalid_reply = 6,     ///< 收到的报文不符合匹配条件
    permission_error = 7,  ///< 权限或 socket 错误
    error = 8              ///< 其他错误
};

/**
 * @struct icmp_error
 * @brief ICMP 错误详情
 */
struct icmp_error {
    icmp_type type{icmp_type::echo_reply}; ///< 错误报文类型
    uint8_t code{0};                       ///< 错误代码
    ip_address sender;                     ///< 错误报文发送者
    string message;                        ///< 可读说明
};

/**
 * @struct ping_result
 * @brief 单次 Ping 结果
 */
struct ping_result {
    ip_address destination;                   ///< 目标地址
    ip_address responder;                     ///< 实际响应者
    milliseconds rtt{0};                      ///< 往返时间
    size_t reply_size{0};                     ///< Echo 数据长度
    uint8_t reply_ttl{0};                     ///< 响应 IP TTL
    uint16_t sequence{0};                     ///< 使用的序列号
    bool success{false};                      ///< 是否收到目标 Echo Reply
    icmp_status status{icmp_status::timeout}; ///< 结果状态
    optional<icmp_error> error;               ///< 错误详情
};

/**
 * @struct ping_options
 * @brief Ping 配置
 */
struct ping_options {
    size_t count{1};             ///< 探测次数
    milliseconds interval{1000}; ///< 探测间隔
    milliseconds timeout{1000};  ///< 单次超时
    size_t payload_size{32};     ///< 自动 payload 长度
    vector<byte_t> payload;      ///< 显式 payload
    uint8_t ttl{64};             ///< 发送 TTL
    uint8_t tos{0};              ///< 发送 TOS
    optional<uint16_t> sequence; ///< 固定序列号；空则自动分配
    optional<ip_address> source; ///< 绑定源地址
};

/**
 * @struct ping_statistics
 * @brief Ping 汇总统计
 */
struct ping_statistics {
    size_t sent{0};          ///< 发送数
    size_t received{0};      ///< 成功接收数
    size_t errors{0};        ///< 错误报文数
    double loss_percent{0};  ///< 丢包率
    milliseconds min_rtt{0}; ///< 最小 RTT
    milliseconds avg_rtt{0}; ///< 平均 RTT
    milliseconds max_rtt{0}; ///< 最大 RTT
    double stddev_rtt{0};    ///< RTT 标准差（毫秒）
};

/**
 * @struct ping_report
 * @brief Ping 多次探测结果
 */
struct ping_report {
    ip_address destination;      ///< 目标地址
    vector<ping_result> replies; ///< 每次探测结果
    ping_statistics statistics;  ///< 汇总统计
};

/**
 * @struct traceroute_hop
 * @brief Traceroute 单跳结果
 */
struct traceroute_hop {
    ip_address address;         ///< 跳点地址，无响应时无效
    vector<milliseconds> rtt;   ///< 每次探测 RTT，超时为 -1
    bool reached{false};        ///< 是否到达目标
    bool unreachable{false};    ///< 是否收到目标不可达
    optional<icmp_error> error; ///< 错误详情
};

/**
 * @struct traceroute_options
 * @brief Traceroute 配置
 */
struct traceroute_options {
    int max_hops{30};                 ///< 最大跳数 1..255
    int probes_per_hop{3};            ///< 每跳探测次数 1..256
    milliseconds probe_timeout{1000}; ///< 单次探测超时
    milliseconds interval{50};        ///< 探测间隔
    size_t payload_size{0};           ///< 自动 payload 长度
    vector<byte_t> payload;           ///< 显式 payload
    uint8_t tos{0};                   ///< 发送 TOS
    optional<ip_address> source;      ///< 绑定源地址
};

/**
 * @struct traceroute_report
 * @brief Traceroute 结果
 */
struct traceroute_report {
    ip_address destination;      ///< 目标地址
    vector<traceroute_hop> hops; ///< 跳点列表
    bool reached{false};         ///< 是否到达目标
    optional<icmp_error> error;  ///< 最后的错误
};

/** @} */ // ICMP

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_ICMP_ICMP_TYPES_HPP__
