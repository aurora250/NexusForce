#ifndef NEFORCE_NETWORK_UTIL_IP_ADDRESS_HPP__
#define NEFORCE_NETWORK_UTIL_IP_ADDRESS_HPP__

/**
 * @file ip_address.hpp
 * @brief IP地址封装类
 *
 * 此文件提供了IP地址的封装类，支持IPv4和IPv6地址。
 */

#include "NeForce/core/async/future/async_result.hpp"
#include "NeForce/core/interface/istringify.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/core/utility/variant.hpp"
#include "NeForce/network/util/ports.hpp"
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <ws2tcpip.h>
#    ifdef max
#        undef max
#    endif
#    ifdef min
#        undef min
#    endif
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <netinet/in.h>
#    ifdef NEFORCE_PLATFORM_FREEBSD
#        include <sys/socket.h>
#    endif
#endif
#ifdef unix
#    undef unix
#endif
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup NetworkUtil 网络工具
 * @{
 */

/**
 * @class ip_address
 * @brief IP地址封装类
 *
 * 封装IPv4和IPv6地址，提供统一的访问接口。
 *
 * 主要功能：
 * - IPv4和IPv6地址的统一表示
 * - 地址解析
 * - 地址格式化
 * - 获取地址族、端口等信息
 * - 通配地址和回环地址生成
 * - 地址比较
 */
class NEFORCE_API ip_address : public istringify<ip_address> {
public:
    using address_type = variant<none_t, ::sockaddr_in, ::sockaddr_in6>; ///< 地址存储类型

    /**
     * @brief 网络地址族类型枚举
     */
    enum class family : int32_t {
        undef = AF_UNSPEC, ///< 未指定地址族，通常用于通配或自动选择
        unix = AF_UNIX,    ///< Unix 域套接字
        inet4 = AF_INET,   ///< IPv4 互联网协议族
        inet6 = AF_INET6,  ///< IPv6 互联网协议族
#if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_FREEBSD)
        netlink = AF_NETLINK,     ///< 内核用户空间通信
        bluetooth = AF_BLUETOOTH, ///< 蓝牙通信协议族
#endif
#ifdef NEFORCE_PLATFORM_LINUX
        packet = AF_PACKET, ///< 链路层数据包套接字
        can = AF_CAN,       ///< CAN 总线协议族
        alg = AF_ALG,       ///< 内核加密 API 接口
        vsock = AF_VSOCK,   ///< 虚拟机套接字
        nfc = AF_NFC,       ///< 近场通信协议族
        xdp = AF_XDP,       ///< 高性能数据路径
#endif
    };

private:
    address_type addr_; ///< 存储的地址

public:
    /**
     * @brief 默认构造函数
     *
     * 创建无效的IP地址对象。
     */
    ip_address() noexcept = default;

    /**
     * @brief 从IPv4地址构造
     * @param addr4 IPv4地址结构
     */
    explicit ip_address(const ::sockaddr_in& addr4) noexcept :
    addr_(addr4) {}

    /**
     * @brief 从IPv6地址构造
     * @param addr6 IPv6地址结构
     */
    explicit ip_address(const ::sockaddr_in6& addr6) noexcept :
    addr_(addr6) {}

    ip_address(const ip_address& other) noexcept = default;
    ip_address& operator=(const ip_address& other) noexcept = default;

    ip_address(ip_address&& other) noexcept = default;
    ip_address& operator=(ip_address&& other) noexcept = default;

    /**
     * @brief 检查地址是否有效
     * @return 有效返回true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept { return !addr_.holds_alternative<none_t>(); }

    /**
     * @brief 检查是否为IPv4地址
     * @return IPv4返回true
     */
    NEFORCE_NODISCARD bool is_ipv4() const noexcept { return addr_.holds_alternative<::sockaddr_in>(); }

    /**
     * @brief 检查是否为IPv6地址
     * @return IPv6返回true
     */
    NEFORCE_NODISCARD bool is_ipv6() const noexcept { return addr_.holds_alternative<::sockaddr_in6>(); }

    /**
     * @brief 获取通配地址
     * @param port 端口号
     * @param f 地址族，默认为INET4
     * @return 通配地址对象
     *
     * 通配地址用于绑定到所有网络接口。
     */
    NEFORCE_NODISCARD static ip_address any(ports port = ports::undef, family f = family::inet4) noexcept;

    /**
     * @brief 获取回环地址
     * @param port 端口号
     * @param f 地址族，默认为INET4
     * @return 回环地址对象
     */
    NEFORCE_NODISCARD static ip_address loopback(ports port = ports::undef, family f = family::inet4) noexcept;

    /**
     * @brief 获取底层指针
     * @return sockaddr指针，无效地址返回nullptr
     */
    NEFORCE_NODISCARD const ::sockaddr* data() const noexcept;

    /**
     * @brief 获取底层指针
     * @return sockaddr指针，无效地址返回nullptr
     */
    NEFORCE_NODISCARD ::sockaddr* data() noexcept;

    /**
     * @brief 获取地址结构大小
     * @return 字节数，无效地址返回0
     */
    NEFORCE_NODISCARD int size() const noexcept;

    /**
     * @brief 获取内部地址存储的常量引用
     * @return variant地址存储
     */
    NEFORCE_NODISCARD const address_type& address() const noexcept { return addr_; }

    /**
     * @brief 获取地址族
     * @return 地址族
     */
    NEFORCE_NODISCARD family address_family() const noexcept;

    /**
     * @brief 获取端口号
     * @return 端口号
     */
    NEFORCE_NODISCARD ports port() const noexcept;

    /**
     * @brief 转换为字符串表示
     * @return 格式化的IP:端口字符串
     *
     * IPv4格式：192.168.1.1:8080
     * IPv6格式：[2001:db8::1]:443
     */
    NEFORCE_NODISCARD string to_string() const;

    /**
     * @brief 从字符串解析IP地址
     * @param host IP地址字符串
     * @param port 端口号
     * @return 解析成功返回ip_address对象，失败返回none
     *
     * 支持IPv4点分十进制和IPv6十六进制格式。
     * 不支持域名解析（如有需要请使用dns_client）。
     */
    NEFORCE_NODISCARD static optional<ip_address> parse(const string& host, ports port = ports{}) noexcept;

    /**
     * @brief 相等比较运算符
     * @param other 另一个IP地址
     * @return 地址和端口都相等返回true
     *
     * 比较IP地址和端口，不比较地址族以外的字段。
     */
    NEFORCE_NODISCARD bool operator==(const ip_address& other) const;

    /**
     * @brief 不等比较运算符
     * @param other 另一个IP地址
     * @return 不相等返回true
     */
    NEFORCE_NODISCARD bool operator!=(const ip_address& other) const { return !(*this == other); }
};


/**
 * @brief 网络地址族类型枚举
 */
using ip_family = ip_address::family;

/** @} */ // NetworkUtil

NEFORCE_BEGIN_INNER__

template <>
struct future_handler<error_code, size_t, ip_address> {
    shared_ptr<promise<pair<size_t, ip_address>>> promise_;

    void operator()(error_code ec, size_t n, ip_address addr) {
        if (ec) {
            promise_->set_exception(_NEFORCE make_exception_ptr(system_exception(ec)));
        } else {
            promise_->set_value(make_pair(n, move(addr)));
        }
    }
};

NEFORCE_END_INNER__

template <>
struct async_result<use_future_t, void(error_code, size_t, ip_address)> {
    using handler_type = inner::future_handler<error_code, size_t, ip_address>;
    using return_type = future<pair<size_t, ip_address>>;
    handler_type handler_;
    explicit async_result(use_future_t /*unused*/) {
        handler_.promise_ = make_shared<promise<pair<size_t, ip_address>>>();
    }
    handler_type get_handler() { return handler_; }
    return_type get() { return handler_.promise_->get_future(); }
};

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_UTIL_IP_ADDRESS_HPP__
