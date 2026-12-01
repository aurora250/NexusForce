#ifndef NEFORCE_NETWORK_UTIL_ARP_HPP__
#define NEFORCE_NETWORK_UTIL_ARP_HPP__

/**
 * @file arp.hpp
 * @brief ARP实现
 *
 * 此文件提供了ARP协议的功能实现，用于将IP地址解析为MAC地址，
 * 通过发送ARP请求并接收ARP应答来获取目标主机的MAC地址。
 */

#include "NeForce/core/memory/unique_ptr.hpp"
#include "NeForce/core/time/duration.hpp"
#include "NeForce/network/util/mac_address.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup NetworkUtil 网络工具
 * @{
 */

/**
 * @class arp
 * @brief ARP协议
 *
 * 提供ARP地址解析功能，将IPv4地址转换为MAC地址。
 * 需要在本地网络中有效，目标主机必须在线且可达。
 *
 * 主要功能：
 * - 从IP地址解析MAC地址
 * - 支持超时控制
 * - 支持指定网络接口
 */
class NEFORCE_API arp {
private:
    struct impl;
    unique_ptr<impl> impl_;

public:
    arp();
    ~arp();

    /**
     * @brief 移动构造函数
     * @param other 源对象
     */
    arp(arp&& other) noexcept;

    /**
     * @brief 移动赋值运算符
     * @param other 源对象
     * @return 自身引用
     */
    arp& operator=(arp&& other) noexcept;

    arp(const arp&) = delete;
    arp& operator=(const arp&) = delete;

    /**
     * @brief 打开ARP解析器
     * @param iface 网络接口名称
     * @return 成功返回true
     */
    bool open(const char* iface = nullptr);

    /**
     * @brief 关闭ARP解析器
     */
    void close() noexcept;

    /**
     * @brief 解析 IP 地址对应的 MAC 地址
     * @param target 目标 IPv4 地址
     * @param timeout 超时时间，默认 1000ms
     * @return MAC 地址
     */
    optional<mac_address> resolve(const ip_address& target, milliseconds timeout = milliseconds(1000));
};

/** @} */ // NetworkUtil

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_UTIL_ARP_HPP__
