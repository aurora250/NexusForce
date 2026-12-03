#ifndef NEFORCE_NETWORK_DNS_DNS_UPDATE_HPP__
#define NEFORCE_NETWORK_DNS_DNS_UPDATE_HPP__

/**
 * @file dns_update.hpp
 * @brief DNS 动态更新（RFC 2136）与 NOTIFY（RFC 1996）客户端
 *
 * @section dns_update_standards 对齐的国际标准
 *
 * - **RFC 2136**：Dynamic Updates in the Domain Name System
 *   https://www.rfc-editor.org/rfc/rfc2136.html
 * - **RFC 1996**：A Mechanism for Prompt Notification of Zone Changes
 *   https://www.rfc-editor.org/rfc/rfc1996.html
 * - **RFC 8945**：Secret Key Transaction Authentication for DNS (TSIG)
 *   https://www.rfc-editor.org/rfc/rfc8945.html
 */

#include "NeForce/core/time/clocks.hpp"
#include "NeForce/network/dns/dns_message.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

/**
 * @addtogroup DNS DNS
 * @{
 */

/**
 * @class dns_update
 * @brief 动态更新请求构造器
 *
 * 负责构造 Zone/Prerequisite/Update 三个逻辑段。
 */
class NEFORCE_API dns_update {
private:
    string zone_;
    dns_class zone_class_;
    uint16_t id_{0};
    vector<dns_record> prerequisites_;
    vector<dns_record> updates_;

public:
    /**
     * @brief 构造函数
     * @param zone 更新区域
     * @param zone_class 区域类，默认 IN
     * @param id 报文 ID，0 表示由客户端发送时生成
     */
    explicit dns_update(string zone, dns_class zone_class = dns_class::internet, uint16_t id = 0);

    /**
     * @brief 添加记录（class IN）
     * @param record 记录，TTL 可为 0
     */
    void add(dns_record record);

    /**
     * @brief 删除指定记录（class NONE）
     * @param record 记录，使用其 name/type/rdata
     */
    void remove(dns_record record);

    /**
     * @brief 删除一个 RRset（class ANY，空 RDATA）
     * @param name 所有者名称
     * @param type 记录类型
     */
    void remove_rrset(string name, dns_record::raw type);

    /**
     * @brief 删除名称下所有 RRset（class ANY，type ANY）
     * @param name 所有者名称
     */
    void remove_name(string name);

    /**
     * @brief 前置条件 RRset 存在（值无关，class ANY，空 RDATA）
     */
    void require_rrset(string name, dns_record::raw type);

    /**
     * @brief 前置条件 RRset 存在且值匹配（class IN）
     */
    void require_record(dns_record record);

    /**
     * @brief 前置条件 RRset 不存在（class NONE，空 RDATA）
     */
    void require_absent(string name, dns_record::raw type);

    /**
     * @brief 前置条件 名称存在（class ANY，type ANY，空 RDATA）
     */
    void require_name(string name);

    /**
     * @brief 前置条件 名称不存在（class NONE，type ANY，空 RDATA）
     */
    void require_name_absent(string name);

    /**
     * @brief 构造更新报文
     * @return DNS UPDATE 消息，opcode=UPDATE，question 为 Zone SOA
     */
    NEFORCE_NODISCARD dns_message build() const;
};


/**
 * @struct dns_update_result
 * @brief 动态更新/NOTIFY 响应
 */
struct dns_update_result {
    dns_response rcode{dns_response::non_error}; ///< 低 4 位响应码
    uint8_t extended_rcode{0};                   ///< EDNS 扩展响应码
    bool success{false};                         ///< 完整响应码为 0
};

/**
 * @class dns_update_client
 * @brief RFC 2136 UPDATE / RFC 1996 NOTIFY 传输客户端
 */
class NEFORCE_API dns_update_client {
public:
    /**
     * @struct config
     * @brief 客户端配置
     */
    struct config {
        string server{"127.0.0.1"}; ///< 权威服务器 IP 或主机名
        ports port{ports::dns};     ///< 服务器端口
        milliseconds timeout{5000}; ///< 单次发送/接收超时
        bool use_tcp{false};        ///< 强制使用 TCP，UDP 截断时也会自动回退
    };

private:
    config config_;

public:
    /**
     * @brief 构造函数
     * @param cfg 客户端配置
     * @throws dns_exception 配置无效时抛出
     */
    explicit dns_update_client(config cfg);

    /**
     * @brief 发送动态更新
     * @param update 更新请求
     * @return 响应结果
     * @throws dns_exception 网络、超时、报文格式或 ID 不匹配时抛出
     */
    NEFORCE_NODISCARD dns_update_result send(const dns_update& update);

    /**
     * @brief 发送 NOTIFY
     * @param zone 区域
     * @param serial 可选的新 SOA 序列号，0 表示不携带
     * @return 响应结果
     */
    NEFORCE_NODISCARD dns_update_result notify(string_view zone, uint32_t serial = 0);
};

/** @} */ // DNS

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_DNS_DNS_UPDATE_HPP__
