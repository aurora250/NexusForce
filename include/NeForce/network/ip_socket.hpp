#ifndef NEFORCE_NETWORK_IP_SOCKET_HPP__
#define NEFORCE_NETWORK_IP_SOCKET_HPP__

/**
 * @file ip_socket.hpp
 * @brief IP 协议族 Socket 基类
 *
 * 此文件提供了面向 IP 协议族的 Socket 基类实现。
 * 在 socket_base 的基础上增加了地址族约束和连接功能。
 */

#include "NeForce/network/socket_base.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SocketBase Socket
 * @{
 */

#pragma pack(push, 1)
/**
 * @struct ip_header
 * @brief IPv4 头部结构定义
 *
 * 定义 IPv4 数据包的头部格式，用于原始套接字操作。
 * 使用位域精确匹配 IPv4 头部字段布局。
 *
 * IPv4头部格式：
 * - 版本(4位) + 头部长度(4位)
 * - 服务类型(8位)
 * - 总长度(16位)
 * - 标识(16位)
 * - 标志(3位) + 片偏移(13位)
 * - 生存时间(8位)
 * - 协议(8位)
 * - 头部校验和(16位)
 * - 源地址(32位)
 * - 目的地址(32位)
 */
struct ip_header {
    uint8_t version_ihl; ///< 版本(高4位) + 头部长度(低4位)
    uint8_t tos;         ///< 服务类型
    uint16_t total_len;  ///< IP数据包总长度
    uint16_t id;         ///< 标识符
    uint16_t frag_off;   ///< 标志和片偏移
    uint8_t ttl;         ///< 生存时间
    uint8_t protocol;    ///< 上层协议类型
    uint16_t checksum;   ///< 头部校验和
    uint32_t src_addr;   ///< 源IP地址
    uint32_t dest_addr;  ///< 目的IP地址

    NEFORCE_NODISCARD uint8_t version() const noexcept { return version_ihl >> 4; }
    NEFORCE_NODISCARD uint8_t ihl() const noexcept { return version_ihl & 0x0F; }
};
#pragma pack(pop)


/**
 * @class ip_socket
 * @brief IP 协议族 Socket 基类
 *
 * 继承自 socket_base，专门用于 IP 协议族的 Socket 操作。
 *
 * 主要功能：
 * - 地址族约束
 * - IPv4/IPv6 地址族检测
 * - 连接操作
 * - IP 头结构定义
 */
class NEFORCE_API ip_socket : public socket_base {
protected:
    ip_family family_ = ip_family::undef; ///< 地址族

    void open_ip(ip_family f, type t, protocol p);

public:
    ip_socket();
    ~ip_socket() override = default;

    ip_socket(ip_socket&&) noexcept;
    ip_socket& operator=(ip_socket&&) noexcept;
    ip_socket(const ip_socket&) = delete;
    ip_socket& operator=(const ip_socket&) = delete;

    /**
     * @brief 从原生句柄构造
     * @param fd 原生 socket 句柄
     */
    explicit ip_socket(native_socket_type fd) noexcept;

    /**
     * @brief 获取地址族
     */
    NEFORCE_NODISCARD ip_family address_family() const noexcept;

    /**
     * @brief 检查是否为 IPv4
     * @return IPv4 返回 true
     */
    NEFORCE_NODISCARD bool is_ipv4() const noexcept;

    /**
     * @brief 检查是否为 IPv6
     * @return IPv6 返回 true
     */
    NEFORCE_NODISCARD bool is_ipv6() const noexcept;

    /**
     * @brief 连接到远程 TCP 端点
     * @param endpoint 远程IP地址和端口
     * @throws socket_exception 连接失败时抛出
     * @throws value_exception socket 未打开或端点无效时抛出
     */
    virtual void connect(const ip_address& endpoint);

    /**
     * @brief 关闭 socket
     * @return 关闭成功返回 true
     */
    bool close() noexcept override;
};

/** @} */ // SocketBase

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_IP_SOCKET_HPP__
