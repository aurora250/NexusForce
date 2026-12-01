#ifndef NEFORCE_NETWORK_DNS_DNS_ZONE_TRANSFER_HPP__
#define NEFORCE_NETWORK_DNS_DNS_ZONE_TRANSFER_HPP__

/**
 * @file dns_zone_transfer.hpp
 * @brief DNS 区域传输（AXFR/IXFR）
 *
 * 通过 TCP（可选 DoT）执行完整区域传输与增量区域传输，按 2 字节长度
 * 前缀读取多消息响应。
 *
 * @section zone_transfer_standards 对齐的国际标准
 *
 * - **RFC 5936**：DNS Zone Transfer Protocol (AXFR)
 *   https://www.rfc-editor.org/rfc/rfc5936.html
 * - **RFC 1995**：Incremental Zone Transfer in DNS (IXFR)
 *   https://www.rfc-editor.org/rfc/rfc1995.html
 * - **RFC 7766**：DNS over TCP 实现要求
 *   https://www.rfc-editor.org/rfc/rfc7766.html
 */

#include "NeForce/network/dns/dns_message.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

/**
 * @addtogroup DNS DNS
 * @{
 */

/**
 * @class dns_zone_transfer
 * @brief DNS 区域传输客户端
 *
 * 支持 AXFR 完整区域传输与 IXFR 增量区域传输。
 *
 * @note 区域传输通常只对授权服务器开放，调用方需确保上游允许该操作
 * @warning 大型区域会一次性读入内存，调用方应自行限制区域规模
 */
class NEFORCE_API dns_zone_transfer {
public:
    /**
     * @struct config
     * @brief 区域传输配置
     */
    struct config {
        string server{"8.8.8.8"};    ///< 授权服务器地址
        ports port{ports::dns};      ///< 服务器端口
        ports dot_port{ports::dot};  ///< DoT 端口
        milliseconds timeout{10000}; ///< 连接与单次读取超时
        bool use_tls{false};         ///< 是否使用 DNS over TLS
        string tls_server_name;      ///< DoT SNI/证书校验名，空时使用 server
        bool verify_tls{true};       ///< 是否校验 DoT 证书
    };

    /**
     * @struct result
     * @brief 区域传输结果
     */
    struct result {
        vector<dns_record> records;  ///< AXFR 全部记录，含起始 SOA 不含结束 SOA
        vector<dns_record> deleted;  ///< IXFR 删除记录，不含 SOA 标记
        vector<dns_record> added;    ///< IXFR 新增记录，不含 SOA 标记
        bool incremental{false};     ///< 是否为 IXFR 增量应答
        uint32_t current_serial{0};  ///< 区域当前 SOA 序列号
        uint32_t previous_serial{0}; ///< IXFR 起始 SOA 序列号
    };

    /**
     * @brief 构造函数
     * @param cfg 传输配置
     */
    explicit dns_zone_transfer(config cfg);

    /**
     * @brief 执行 AXFR 完整区域传输
     * @param zone 区域名称
     * @return 传输结果
     * @throws dns_exception 连接/协议/格式错误时抛出
     */
    NEFORCE_NODISCARD result axfr(string_view zone);

    /**
     * @brief 执行 IXFR 增量区域传输
     * @param zone 区域名称
     * @param serial 客户端当前 SOA 序列号
     * @return 传输结果，服务器不支持增量时返回完整区域
     * @throws dns_exception 连接/协议/格式错误时抛出
     */
    NEFORCE_NODISCARD result ixfr(string_view zone, uint32_t serial);

private:
    config config_;
};

/** @} */ // DNS

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_DNS_DNS_ZONE_TRANSFER_HPP__
