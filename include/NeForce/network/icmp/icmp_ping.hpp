#ifndef NEFORCE_NETWORK_ICMP_ICMP_PING_HPP__
#define NEFORCE_NETWORK_ICMP_ICMP_PING_HPP__

/**
 * @file icmp_ping.hpp
 * @brief ICMP Ping 引擎
 */

#include "NeForce/network/icmp/icmp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_ICMP__

/**
 * @addtogroup ICMP ICMP
 * @{
 */

/**
 * @class icmp_ping
 * @brief Ping 引擎
 */
class NEFORCE_API icmp_ping {
private:
    icmp_socket* socket_; ///< ICMP Socket

public:
    /**
     * @brief 构造 Ping 引擎
     * @param socket 已打开或可打开的 ICMP Socket
     */
    explicit icmp_ping(icmp_socket& socket) noexcept;

    icmp_ping(const icmp_ping&) = delete;
    icmp_ping& operator=(const icmp_ping&) = delete;

    /**
     * @brief 执行单次 Ping
     * @param destination 目标 IPv4 地址
     * @param options Ping 配置
     * @return Ping 结果
     * @throws value_exception 参数非法时抛出
     * @throws socket_exception 发送/接收失败时抛出
     */
    NEFORCE_NODISCARD ping_result ping(const ip_address& destination, const ping_options& options = {});

    /**
     * @brief 执行多次 Ping 并统计
     * @param destination 目标 IPv4 地址
     * @param options Ping 配置
     * @return 结果统计
     * @throws value_exception count 为 0 或参数非法时抛出
     * @throws socket_exception 发送/接收失败时抛出
     */
    NEFORCE_NODISCARD ping_report run(const ip_address& destination, const ping_options& options = {});

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步执行多次 Ping 并统计
     * @param destination 目标 IPv4 地址
     * @param options Ping 配置
     * @param slot 取消槽
     * @return 结果统计或错误码
     */
    task<result<ping_report>> async_run(ip_address destination, ping_options options = {}, cancellation_slot slot = {});
#endif
};

/** @} */ // ICMP

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_ICMP_ICMP_PING_HPP__
