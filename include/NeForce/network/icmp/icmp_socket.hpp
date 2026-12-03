#ifndef NEFORCE_NETWORK_ICMP_ICMP_SOCKET_HPP__
#define NEFORCE_NETWORK_ICMP_ICMP_SOCKET_HPP__

/**
 * @file icmp_socket.hpp
 * @brief ICMPv4 原始 Socket、同步/异步 Ping 与 Traceroute 基础能力
 */

#include "NeForce/core/async/coroutine/task.hpp"
#include "NeForce/core/async/coroutine/timer.hpp"
#include "NeForce/network/icmp/icmp_message.hpp"
#include "NeForce/network/icmp/icmp_types.hpp"
#include "NeForce/network/ip_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_ICMP__

/**
 * @addtogroup ICMP ICMP
 * @{
 */

/**
 * @class icmp_socket
 * @brief IPv4 ICMP 原始 Socket
 * @note 原始 ICMP Socket 在 Linux/macOS/FreeBSD 需要 root/CAP_NET_RAW，Windows 需要管理员权限
 */
class NEFORCE_API icmp_socket final : public ip_socket {
public:
    icmp_socket();
    ~icmp_socket() override;

    /**
     * @brief 从原生句柄构造
     * @param fd 原生 Socket 句柄
     */
    explicit icmp_socket(native_socket_type fd) noexcept;

    icmp_socket(const icmp_socket&) = delete;
    icmp_socket& operator=(const icmp_socket&) = delete;
    icmp_socket(icmp_socket&&) noexcept;
    icmp_socket& operator=(icmp_socket&&) noexcept;

    /**
     * @brief 打开 IPv4 原始 ICMP Socket
     * @throws socket_exception 创建失败时抛出
     */
    void open();

    /**
     * @brief 打开指定地址族的 ICMP Socket
     * @param family 地址族；当前只支持 inet4
     * @throws value_exception 地址族不支持时抛出
     * @throws socket_exception 创建失败时抛出
     */
    void open(ip_family family);

    /**
     * @brief 设置默认发送 TTL
     * @param ttl 1..255
     * @throws value_exception 越界时抛出
     */
    void set_default_ttl(uint8_t ttl);

    /**
     * @brief 设置默认发送 TOS
     * @param tos TOS 字节
     */
    void set_default_tos(uint8_t tos) noexcept;

    /**
     * @brief 获取默认发送 TTL
     * @return TTL
     */
    NEFORCE_NODISCARD uint8_t default_ttl() const noexcept;

    /**
     * @brief 获取默认发送 TOS
     * @return TOS
     */
    NEFORCE_NODISCARD uint8_t default_tos() const noexcept;

    /**
     * @brief 绑定源地址
     * @param source 源 IPv4 地址
     * @throws value_exception 地址无效或不是 IPv4 时抛出
     * @throws socket_exception 绑定失败时抛出
     */
    void bind_source(const ip_address& source);

    /**
     * @brief 清除源地址绑定
     */
    void clear_source() noexcept;

    /**
     * @brief 发送一条 ICMP 报文
     * @param message 合法 ICMP 报文
     * @param destination 目标 IPv4 地址
     * @param ttl 发送 TTL
     * @param tos 发送 TOS
     * @throws value_exception 参数非法或 socket 未打开时抛出
     * @throws socket_exception 发送失败或发送长度不完整时抛出
     */
    void send(const icmp_message& message, const ip_address& destination, uint8_t ttl, uint8_t tos);

    /**
     * @brief 使用默认 TTL/TOS 发送 ICMP 报文
     * @param message ICMP 报文
     * @param destination 目标 IPv4 地址
     * @throws value_exception 参数非法或 socket 未打开时抛出
     * @throws socket_exception 发送失败或发送长度不完整时抛出
     */
    void send(const icmp_message& message, const ip_address& destination);

    /**
     * @brief 接收并匹配一条 ICMP 响应
     * @param target 目标地址
     * @param identifier 期望 ID
     * @param sequence 期望 Sequence
     * @param timeout 超时
     * @param allow_errors 是否接受 Time Exceeded/Destination Unreachable/Parameter Problem
     * @return 匹配的 IPv4+ICMP 包，超时返回空
     * @throws value_exception socket 未打开或参数非法时抛出
     * @throws socket_exception 接收失败时抛出
     * @note Windows raw socket 可能不交付 Time Exceeded
     */
    NEFORCE_NODISCARD optional<icmp_packet> receive(const ip_address& target, uint16_t identifier, uint16_t sequence,
                                                    milliseconds timeout, bool allow_errors = true);

    /**
     * @brief 判断收到的包是否匹配一次探测
     * @param packet 已解析的 IPv4+ICMP 包
     * @param target 目标地址
     * @param identifier 期望 ID
     * @param sequence 期望 Sequence
     * @param allow_errors 是否接受错误类响应
     * @return 匹配返回 true
     */
    NEFORCE_NODISCARD static bool accepts_response(const icmp_packet& packet, const ip_address& target,
                                                   uint16_t identifier, uint16_t sequence,
                                                   bool allow_errors = true) noexcept;

    /**
     * @brief 单次同步 Ping
     * @param dest 目标 IPv4 地址
     * @param timeout 超时
     * @param sequence 序列号；0 表示自动分配
     * @param data 附加数据
     * @param data_len 附加数据长度
     * @return Ping 结果
     * @throws value_exception 参数非法或 socket 未打开时抛出
     * @throws socket_exception 发送/接收失败时抛出
     */
    NEFORCE_NODISCARD ping_result ping(const ip_address& dest, milliseconds timeout, uint16_t sequence = 0,
                                       const void* data = nullptr, size_t data_len = 0);

    /**
     * @brief 单次同步 Ping
     * @param dest 目标 IPv4 地址
     * @param options Ping 配置
     * @return Ping 结果
     * @throws value_exception 参数非法或 socket 未打开时抛出
     * @throws socket_exception 发送/接收失败时抛出
     */
    NEFORCE_NODISCARD ping_result ping(const ip_address& dest, const ping_options& options);

    /**
     * @brief 同步 Traceroute
     * @param dest 目标 IPv4 地址
     * @param max_hops 最大跳数 1..255
     * @param probe_timeout 单次探测超时
     * @param probes_per_hop 每跳探测次数 1..256
     * @return 跳点列表
     * @throws value_exception 参数非法或 socket 未打开时抛出
     * @throws socket_exception 发送/接收失败时抛出
     */
    NEFORCE_NODISCARD vector<traceroute_hop> traceroute(const ip_address& dest, int max_hops = 30,
                                                        milliseconds probe_timeout = milliseconds(1000),
                                                        int probes_per_hop = 3);

    /**
     * @brief 同步 Traceroute
     * @param dest 目标 IPv4 地址
     * @param options Traceroute 配置
     * @return 跳点列表
     * @throws value_exception 参数非法或 socket 未打开时抛出
     * @throws socket_exception 发送/接收失败时抛出
     */
    NEFORCE_NODISCARD vector<traceroute_hop> traceroute(const ip_address& dest, const traceroute_options& options);

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步 Ping
     * @param dest 目标 IPv4 地址
     * @param timeout 超时
     * @param sequence 序列号；0 表示自动分配
     * @param data 附加数据
     * @param data_len 附加数据长度
     * @param slot 取消槽
     * @return Ping 结果或错误码
     */
    task<result<ping_result>> async_ping(ip_address dest, milliseconds timeout, uint16_t sequence = 0,
                                         const void* data = nullptr, size_t data_len = 0, cancellation_slot slot = {});

    /**
     * @brief 异步 Ping
     * @param dest 目标 IPv4 地址
     * @param options Ping 配置
     * @param slot 取消槽
     * @return Ping 结果或错误码
     */
    task<result<ping_result>> async_ping(ip_address dest, ping_options options, cancellation_slot slot = {});

    /**
     * @brief 异步 Traceroute
     * @param dest 目标 IPv4 地址
     * @param options Traceroute 配置
     * @param slot 取消槽
     * @return 跳点列表或错误码
     */
    task<result<vector<traceroute_hop>>> async_traceroute(ip_address dest, traceroute_options options = {},
                                                          cancellation_slot slot = {});
#endif

private:
    uint8_t default_ttl_{64};     ///< 默认发送 TTL
    uint8_t default_tos_{0};      ///< 默认发送 TOS
    optional<ip_address> source_; ///< 绑定的源地址

    void apply_socket_options(uint8_t ttl, uint8_t tos);
    NEFORCE_NODISCARD ping_result ping_impl(const ip_address& dest, const ping_options& options);

#ifdef NEFORCE_STANDARD_20
    task<result<icmp_packet>> async_receive_impl(ip_address target, uint16_t identifier, uint16_t sequence,
                                                 bool allow_errors, milliseconds timeout, cancellation_slot slot);
#endif
};

/** @} */ // ICMP

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_ICMP_ICMP_SOCKET_HPP__
