#ifndef NEFORCE_NETWORK_ICMP_ICMP_MESSAGE_HPP__
#define NEFORCE_NETWORK_ICMP_ICMP_MESSAGE_HPP__

/**
 * @file icmp_message.hpp
 * @brief ICMPv4 报文、IPv4 封装与 RFC 4884 扩展解析
 *
 * 提供 ICMPv4 类型/代码、Echo、错误报文、时间戳、地址掩码、RFC 4884 扩展对象、
 * Internet 校验和以及 IPv4 原始报文解析。
 */

#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/memory/endian.hpp"
#include "NeForce/network/util/ip_address.hpp"
#include "NeForce/network/util/network_exception.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct icmp_exception
 * @brief ICMP 操作异常
 */
NEFORCE_ERROR_BUILD_NETWORK_CLASS(icmp_exception, "ICMP Operation Failed.")

/** @} */ // Exceptions

NEFORCE_BEGIN_ICMP__

/**
 * @addtogroup ICMP ICMP
 * @{
 */

/**
 * @enum icmp_type
 * @brief ICMPv4 消息类型
 */
enum class icmp_type : uint8_t {
    echo_reply = 0,              ///< Echo Reply
    destination_unreachable = 3, ///< Destination Unreachable
    source_quench = 4,           ///< Source Quench（已废弃）
    redirect = 5,                ///< Redirect
    echo_request = 8,            ///< Echo Request
    router_advertisement = 9,    ///< Router Advertisement
    router_solicitation = 10,    ///< Router Solicitation
    time_exceeded = 11,          ///< Time Exceeded
    parameter_problem = 12,      ///< Parameter Problem
    timestamp = 13,              ///< Timestamp Request
    timestamp_reply = 14,        ///< Timestamp Reply
    information_request = 15,    ///< Information Request（已废弃）
    information_reply = 16,      ///< Information Reply（已废弃）
    address_mask_request = 17,   ///< Address Mask Request（已废弃）
    address_mask_reply = 18,     ///< Address Mask Reply（已废弃）
    extended_echo_request = 42,  ///< Extended Echo Request
    extended_echo_reply = 43     ///< Extended Echo Reply
};

/**
 * @enum destination_unreachable_code
 * @brief Destination Unreachable 的 Code
 */
enum class destination_unreachable_code : uint8_t {
    net_unreachable = 0,           ///< 网络不可达
    host_unreachable = 1,          ///< 主机不可达
    protocol_unreachable = 2,      ///< 协议不可达
    port_unreachable = 3,          ///< 端口不可达
    fragmentation_needed = 4,      ///< 需要分片且 DF 置位
    source_route_failed = 5,       ///< 源路由失败
    network_unknown = 6,           ///< 网络未知
    host_unknown = 7,              ///< 主机未知
    source_host_isolated = 8,      ///< 源主机被隔离
    network_prohibited = 9,        ///< 网络被管理禁止
    host_prohibited = 10,          ///< 主机被管理禁止
    network_tos_unreachable = 11,  ///< 按 TOS 网络不可达
    host_tos_unreachable = 12,     ///< 按 TOS 主机不可达
    communication_prohibited = 13, ///< 通信被管理禁止
    precedence_violation = 14,     ///< 优先级违规
    precedence_cutoff = 15         ///< 优先级截断
};

/**
 * @enum time_exceeded_code
 * @brief Time Exceeded 的 Code
 */
enum class time_exceeded_code : uint8_t {
    ttl_exceeded = 0,      ///< TTL 在传输中耗尽
    reassembly_timeout = 1 ///< 分片重组超时
};

/**
 * @enum redirect_code
 * @brief Redirect 的 Code
 */
enum class redirect_code : uint8_t {
    network = 0,     ///< 网络重定向
    host = 1,        ///< 主机重定向
    tos_network = 2, ///< TOS 与网络重定向
    tos_host = 3     ///< TOS 与主机重定向
};

/**
 * @enum parameter_problem_code
 * @brief Parameter Problem 的 Code
 */
enum class parameter_problem_code : uint8_t {
    pointer_indicates_error = 0, ///< Pointer 指出错误
    missing_required_option = 1, ///< 缺少必需选项
    bad_length = 2               ///< 长度错误
};


#pragma pack(push, 1)
/**
 * @struct icmp_header
 * @brief Echo/Timestamp 类 ICMP 的 8 字节头
 *
 * @note 错误类 ICMP 的第 5-8 字节不是 ID/Sequence，应通过 icmp_message 访问。
 */
struct icmp_header {
    uint8_t type;      ///< 消息类型
    uint8_t code;      ///< 消息代码
    uint16_t checksum; ///< 校验和
    uint16_t id;       ///< 标识符（Echo/Timestamp）
    uint16_t sequence; ///< 序列号（Echo/Timestamp）
};
#pragma pack(pop)

static_assert(sizeof(icmp_header) == 8, "ICMP header must be 8 bytes");


/**
 * @struct icmp_echo
 * @brief Echo Request/Reply 的可变部分
 */
struct icmp_echo {
    uint16_t identifier{0}; ///< 标识符
    uint16_t sequence{0};   ///< 序列号
    byte_vector data;       ///< Echo 数据
};

/**
 * @struct icmp_destination_unreachable
 * @brief Destination Unreachable 的可变部分
 */
struct icmp_destination_unreachable {
    uint8_t code{0};               ///< Code
    uint16_t next_hop_mtu{0};      ///< Code 4 的下一跳 MTU
    byte_vector original_datagram; ///< 原始 IP 报文
};

/**
 * @struct icmp_redirect
 * @brief Redirect 的可变部分
 */
struct icmp_redirect {
    uint8_t code{0};               ///< Code
    ip_address gateway;            ///< 新网关
    byte_vector original_datagram; ///< 原始 IP 报文
};

/**
 * @struct icmp_time_exceeded
 * @brief Time Exceeded 的可变部分
 */
struct icmp_time_exceeded {
    uint8_t code{0};               ///< Code
    byte_vector original_datagram; ///< 原始 IP 报文
};

/**
 * @struct icmp_parameter_problem
 * @brief Parameter Problem 的可变部分
 */
struct icmp_parameter_problem {
    uint8_t code{0};               ///< Code
    uint8_t pointer{0};            ///< 错误字节偏移
    byte_vector original_datagram; ///< 原始 IP 报文
};

/**
 * @struct icmp_timestamp
 * @brief Timestamp Request/Reply 的可变部分
 */
struct icmp_timestamp {
    uint16_t identifier{0}; ///< 标识符
    uint16_t sequence{0};   ///< 序列号
    uint32_t originate{0};  ///< 发起时间戳
    uint32_t receive{0};    ///< 接收时间戳
    uint32_t transmit{0};   ///< 发送时间戳
};

/**
 * @struct icmp_address_mask
 * @brief Address Mask Request/Reply 的可变部分
 */
struct icmp_address_mask {
    uint16_t identifier{0}; ///< 标识符
    uint16_t sequence{0};   ///< 序列号
    uint32_t mask{0};       ///< 网络序地址掩码
};

/**
 * @struct icmp_extension_object
 * @brief RFC 4884 扩展对象
 */
struct icmp_extension_object {
    uint16_t length{0};   ///< 对象总长度
    uint8_t class_num{0}; ///< 对象类
    uint8_t c_type{0};    ///< 对象子类型
    byte_vector payload;  ///< 对象载荷
};

/**
 * @struct icmp_extension
 * @brief RFC 4884 多部分消息扩展
 */
struct icmp_extension {
    uint8_t version{0};                    ///< 扩展版本，RFC 4884 为 2
    uint16_t checksum{0};                  ///< 扩展校验和，0 表示未提供
    bool valid_checksum{false};            ///< 扩展校验和是否有效
    vector<icmp_extension_object> objects; ///< 扩展对象
};

/**
 * @brief 计算 Internet 校验和
 * @param data 待校验数据
 * @return 16 位反码和，对含校验和的完整报文返回 0
 */
NEFORCE_NODISCARD NEFORCE_API uint16_t internet_checksum(memory_view<const byte_t> data) noexcept;


/**
 * @class icmp_message
 * @brief ICMPv4 报文
 */
class NEFORCE_API icmp_message {
public:
    icmp_message() noexcept;

    /**
     * @brief 解析 ICMP 报文
     * @param data 从 ICMP Type 开始的字节
     * @return 解析结果
     * @throws icmp_exception 长度不足 8 时抛出
     */
    NEFORCE_NODISCARD static icmp_message parse(memory_view<const byte_t> data);

    /**
     * @brief 构造 Echo Request
     * @param identifier 标识符
     * @param sequence 序列号
     * @param data Echo 数据
     * @return ICMP 报文
     */
    NEFORCE_NODISCARD static icmp_message make_echo_request(uint16_t identifier, uint16_t sequence,
                                                            memory_view<const byte_t> data = {});

    /**
     * @brief 构造 Echo Reply
     * @param identifier 标识符
     * @param sequence 序列号
     * @param data Echo 数据
     * @return ICMP 报文
     */
    NEFORCE_NODISCARD static icmp_message make_echo_reply(uint16_t identifier, uint16_t sequence,
                                                          memory_view<const byte_t> data = {});

    /**
     * @brief 构造 Destination Unreachable
     * @param code Code
     * @param original 原始 IP 报文（至少 IP 头 + 8 字节）
     * @param next_hop_mtu Code 4 的下一跳 MTU
     * @return ICMP 报文
     * @throws icmp_exception 原始报文过短时抛出
     */
    NEFORCE_NODISCARD static icmp_message make_destination_unreachable(uint8_t code, memory_view<const byte_t> original,
                                                                       uint16_t next_hop_mtu = 0);

    /**
     * @brief 构造 Time Exceeded
     * @param code Code
     * @param original 原始 IP 报文
     * @return ICMP 报文
     * @throws icmp_exception 原始报文过短时抛出
     */
    NEFORCE_NODISCARD static icmp_message make_time_exceeded(uint8_t code, memory_view<const byte_t> original);

    /**
     * @brief 构造 Parameter Problem
     * @param code Code
     * @param pointer 错误字节偏移
     * @param original 原始 IP 报文
     * @return ICMP 报文
     * @throws icmp_exception 原始报文过短时抛出
     */
    NEFORCE_NODISCARD static icmp_message make_parameter_problem(uint8_t code, uint8_t pointer,
                                                                 memory_view<const byte_t> original);

    /**
     * @brief 构造 Redirect
     * @param code Code
     * @param gateway 新网关
     * @param original 原始 IP 报文
     * @return ICMP 报文
     * @throws icmp_exception 网关无效或原始报文过短时抛出
     */
    NEFORCE_NODISCARD static icmp_message make_redirect(uint8_t code, const ip_address& gateway,
                                                        memory_view<const byte_t> original);

    /**
     * @brief 构造 Timestamp Request
     * @param identifier 标识符
     * @param sequence 序列号
     * @param originate 发起时间戳
     * @return ICMP 报文
     */
    NEFORCE_NODISCARD static icmp_message make_timestamp_request(uint16_t identifier, uint16_t sequence,
                                                                 uint32_t originate = 0);

    /**
     * @brief 构造 Timestamp Reply
     * @param identifier 标识符
     * @param sequence 序列号
     * @param originate 发起时间戳
     * @param receive 接收时间戳
     * @param transmit 发送时间戳
     * @return ICMP 报文
     */
    NEFORCE_NODISCARD static icmp_message make_timestamp_reply(uint16_t identifier, uint16_t sequence,
                                                               uint32_t originate, uint32_t receive, uint32_t transmit);

    /**
     * @brief 构造 Address Mask Request/Reply
     * @param type 类型（17 请求 / 18 应答）
     * @param identifier 标识符
     * @param sequence 序列号
     * @param mask 地址掩码（主机序）
     * @return ICMP 报文
     * @throws icmp_exception 类型不是 17/18 时抛出
     */
    NEFORCE_NODISCARD static icmp_message make_address_mask(icmp_type type, uint16_t identifier, uint16_t sequence,
                                                            uint32_t mask);

    /**
     * @brief 获取消息类型
     * @return 类型
     */
    NEFORCE_NODISCARD icmp_type type() const noexcept;

    /**
     * @brief 获取消息代码
     * @return Code
     */
    NEFORCE_NODISCARD uint8_t code() const noexcept;

    /**
     * @brief 获取校验和（网络序转主机序）
     * @return 校验和
     */
    NEFORCE_NODISCARD uint16_t checksum() const noexcept;

    /**
     * @brief 获取原始 ICMP 字节
     * @return 原始字节
     */
    NEFORCE_NODISCARD const byte_vector& raw() const noexcept;

    /**
     * @brief 获取第 5-8 字节
     * @return 4 字节视图
     */
    NEFORCE_NODISCARD memory_view<const byte_t> rest_of_header() const noexcept;

    /**
     * @brief 获取第 9 字节之后的数据
     * @return 载荷视图
     */
    NEFORCE_NODISCARD memory_view<const byte_t> payload() const noexcept;

    /**
     * @brief 获取原始 IP 报文
     * @return 原始报文视图，非错误消息或长度非法时为空
     */
    NEFORCE_NODISCARD memory_view<const byte_t> original_datagram() const noexcept;

    /**
     * @brief 是否带有 RFC 4884 扩展
     * @return 有合法扩展返回 true
     */
    NEFORCE_NODISCARD bool has_extension() const;

    /**
     * @brief 获取 RFC 4884 扩展
     * @return 扩展，不存在或非法时为空
     */
    NEFORCE_NODISCARD optional<icmp_extension> extension() const;

    /**
     * @brief 校验 ICMP Checksum
     * @return 通过返回 true
     */
    NEFORCE_NODISCARD bool verify_checksum() const noexcept;

    /**
     * @brief 按 RFC 792/IANA 校验语法
     * @return 合法返回 true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 重新计算并写入 Checksum
     */
    void update_checksum() noexcept;

    /**
     * @brief 获取 Echo 结构
     * @return Echo 数据，类型不是 0/8 或长度不足时为空
     */
    NEFORCE_NODISCARD optional<icmp_echo> echo() const;

    /**
     * @brief 获取 Destination Unreachable 结构
     * @return Destination Unreachable 结构，类型不匹配或长度不足时为空
     */
    NEFORCE_NODISCARD optional<icmp_destination_unreachable> destination_unreachable() const;

    /**
     * @brief 获取 Redirect 结构
     * @return Redirect 结构，类型不匹配或长度不足时为空
     */
    NEFORCE_NODISCARD optional<icmp_redirect> redirect() const;

    /**
     * @brief 获取 Time Exceeded 结构
     * @return Time Exceeded 结构，类型不匹配或长度不足时为空
     */
    NEFORCE_NODISCARD optional<icmp_time_exceeded> time_exceeded() const;

    /**
     * @brief 获取 Parameter Problem 结构
     * @return Parameter Problem 结构，类型不匹配或长度不足时为空
     */
    NEFORCE_NODISCARD optional<icmp_parameter_problem> parameter_problem() const;

    /**
     * @brief 获取 Timestamp 结构
     * @return Timestamp 结构，类型不是 13/14 或长度不足时为空
     */
    NEFORCE_NODISCARD optional<icmp_timestamp> timestamp() const;

    /**
     * @brief 获取 Address Mask 结构
     * @return Address Mask 结构，类型不是 17/18 或长度不足时为空
     */
    NEFORCE_NODISCARD optional<icmp_address_mask> address_mask() const;

    /**
     * @brief 序列化为字节
     * @return ICMP 字节
     */
    NEFORCE_NODISCARD byte_vector serialize() const;

private:
    byte_vector raw_; ///< 完整 ICMP 报文
};

/**
 * @struct icmp_packet
 * @brief 解析后的 IPv4 ICMP 数据包
 */
struct NEFORCE_API icmp_packet {
    ip_address source;             ///< IPv4 源地址
    ip_address destination;        ///< IPv4 目的地址
    uint8_t ttl{0};                ///< IP TTL
    uint8_t tos{0};                ///< IP TOS
    uint16_t identification{0};    ///< IP Identification
    bool more_fragments{false};    ///< MF
    bool dont_fragment{false};     ///< DF
    bool valid_ip_checksum{false}; ///< IPv4 头校验和是否有效
    size_t header_length{0};       ///< IPv4 头长度
    icmp_message message;          ///< ICMP 报文

    /**
     * @brief 从原始 IPv4 报文解析
     * @param data 从 IPv4 头开始的字节
     * @return 解析结果
     * @throws icmp_exception 字段非法时抛出
     */
    NEFORCE_NODISCARD static icmp_packet parse(memory_view<const byte_t> data);
};

/** @} */ // ICMP

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_ICMP_ICMP_MESSAGE_HPP__
