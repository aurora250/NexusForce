#ifndef NEFORCE_NETWORK_ICMP_ICMP_TRACEROUTE_HPP__
#define NEFORCE_NETWORK_ICMP_ICMP_TRACEROUTE_HPP__

/**
 * @file icmp_traceroute.hpp
 * @brief ICMP Traceroute 引擎
 */

#include "NeForce/network/icmp/icmp_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_ICMP__

/**
 * @addtogroup ICMP ICMP
 * @{
 */

/**
 * @class icmp_traceroute
 * @brief Traceroute 引擎
 */
class NEFORCE_API icmp_traceroute {
private:
    icmp_socket* socket_; ///< ICMP Socket

public:
    /**
     * @brief 构造 Traceroute 引擎
     * @param socket ICMP Socket
     */
    explicit icmp_traceroute(icmp_socket& socket) noexcept;

    icmp_traceroute(const icmp_traceroute&) = delete;
    icmp_traceroute& operator=(const icmp_traceroute&) = delete;

    /**
     * @brief 同步执行 Traceroute
     * @param destination 目标 IPv4 地址
     * @param options Traceroute 配置
     * @return Traceroute 报告
     * @throws value_exception 参数非法或 socket 未打开时抛出
     * @throws socket_exception 发送/接收失败时抛出
     */
    NEFORCE_NODISCARD traceroute_report run(const ip_address& destination, const traceroute_options& options = {});

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步执行 Traceroute
     * @param destination 目标 IPv4 地址
     * @param options Traceroute 配置
     * @param slot 取消槽
     * @return Traceroute 报告或错误码
     */
    task<result<traceroute_report>> async_run(ip_address destination, traceroute_options options = {},
                                              cancellation_slot slot = {});
#endif
};

/** @} */ // ICMP

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_ICMP_ICMP_TRACEROUTE_HPP__
