#ifndef NEFORCE_NETWORK_UDP_SOCKET_HPP__
#define NEFORCE_NETWORK_UDP_SOCKET_HPP__

/**
 * @file udp_socket.hpp
 * @brief UDP Socket 实现
 *
 * 此文件提供了 UDP Socket 的完整实现，支持无连接的数据报发送和接收。
 */

#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/memory_view.hpp"
#include "NeForce/network/ip_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup UDP UDP
 * @{
 */

/**
 * @class udp_socket
 * @brief UDP Socket 类
 *
 * 主要功能：
 * - UDP socket 创建和打开
 * - 向指定端点发送数据报
 * - 从任意端点接收数据报
 * - 已连接 UDP socket 的发送/接收
 * - 获取发送方地址信息
 *
 * @note 数据报大小受 MTU 限制，通常建议不超过 65507 字节
 */
class NEFORCE_API udp_socket final : public ip_socket {
public:
    udp_socket();
    ~udp_socket() override;

    udp_socket(const udp_socket&) = delete;
    udp_socket& operator=(const udp_socket&) = delete;
    udp_socket(udp_socket&&) noexcept;
    udp_socket& operator=(udp_socket&&) noexcept;

    /**
     * @brief 打开 UDP socket
     * @param f 地址族
     * @throws socket_exception 创建失败时抛出
     */
    void open(ip_family f = ip_family::inet4);

    /**
     * @brief 向指定端点发送数据报
     * @param data 要发送的数据
     * @param endpoint 目标端点地址
     * @param flags 发送标志
     * @return 实际发送的字节数
     * @throws socket_exception 发送失败时抛出
     * @throws value_exception socket 未打开或端点无效时抛出
     */
    ssize_t send_to(memory_view<const char> data, const ip_address& endpoint, int flags = 0);

    /**
     * @brief 向已连接的端点发送数据
     * @param data 要发送的数据
     * @param flags 发送标志
     * @return 实际发送的字节数
     * @throws socket_exception 发送失败时抛出
     * @throws value_exception socket 未打开时抛出
     */
    ssize_t send(memory_view<const char> data, int flags = 0);

    /**
     * @brief 接收数据报并获取发送方地址
     * @param buffer 接收缓冲区
     * @param flags 接收标志
     * @return 接收的字节数和发送方地址的 pair
     * @throws socket_exception 接收失败时抛出
     * @throws value_exception socket 未打开或缓冲区为空时抛出
     */
    pair<ssize_t, ip_address> receive_from(memory_view<char> buffer, int flags = 0);

    /**
     * @brief 从已连接的端点接收数据
     * @param buffer 接收缓冲区
     * @param flags 接收标志
     * @return 实际接收的字节数
     * @throws socket_exception 接收失败时抛出
     * @throws value_exception socket 未打开或缓冲区为空时抛出
     */
    ssize_t receive(memory_view<char> buffer, int flags = 0);

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步接收数据报
     * @param buffer 接收缓冲区
     * @param slot 取消槽
     * @return 接收字节数与发送方地址，或错误码
     */
    task<result<pair<size_t, ip_address>>> async_receive_from(memory_view<char> buffer, cancellation_slot slot = {});

    /**
     * @brief 异步发送数据报
     * @param data 要发送的数据
     * @param endpoint 目标端点地址
     * @param slot 取消槽
     * @return 发送字节数或错误码
     */
    task<result<size_t>> async_send_to(memory_view<const char> data, ip_address endpoint, cancellation_slot slot = {});
#endif
};

/** @} */ // UDP

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_UDP_SOCKET_HPP__
