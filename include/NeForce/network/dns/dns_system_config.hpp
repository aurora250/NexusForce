#ifndef NEFORCE_NETWORK_DNS_DNS_SYSTEM_CONFIG_HPP__
#define NEFORCE_NETWORK_DNS_DNS_SYSTEM_CONFIG_HPP__

/**
 * @file dns_system_config.hpp
 * @brief 系统 DNS 配置
 *
 * 此文件提供了操作系统存根解析器（stub resolver）配置的读取与复用能力，
 * 支持 resolv.conf 文本格式与 Windows 注册表两种来源。
 */

#include "NeForce/core/file/path.hpp"
#include "NeForce/core/time/duration.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/core/utility/pair.hpp"
#include "NeForce/network/util/ip_address.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

/**
 * @addtogroup DNS DNS
 * @{
 */

/**
 * @class dns_system_config
 * @brief 系统 DNS 配置
 *
 * 描述操作系统存根解析器的有效配置：
 * 名称服务器、搜索域、ndots、单次查询超时、重试次数、轮换开关、sortlist 映射以及来源路径。
 * 支持从 resolv.conf 文本或当前平台加载，并通过 reload_if_changed 检测来源变化后重新加载。
 */
class NEFORCE_API dns_system_config {
public:
    vector<string> nameservers;                    ///< 名称服务器地址列表
    vector<string> search_domains;                 ///< 搜索域列表，按优先级排列
    uint8_t ndots{1};                              ///< 名称中的点数阈值，取值范围 0-15
    milliseconds timeout{5000};                    ///< 单次查询超时时间
    uint8_t attempts{2};                           ///< 每个名称服务器的重试次数，取值范围 1-5
    bool rotate{false};                            ///< 是否在多个名称服务器之间轮换
    vector<pair<ip_address, ip_address>> sortlist; ///< sortlist 地址/掩码对列表
    path source_path;                              ///< 配置来源路径/注册表路径
    bool single_request{false};                    ///< 是否启用 single-request 选项
    bool trust_ad{false};                          ///< 是否启用 trust-ad 选项

private:
    uint64_t content_digest_{0};
    bool has_snapshot_{false};
    bool from_registry_{false};

public:
    /**
     * @brief 从 resolv.conf 格式文件加载配置
     * @param file 配置文件路径
     * @return 解析成功返回配置，文件无法打开时返回 none
     *
     * 支持 nameserver、domain、search、options、sortlist 指令以及 "#" 和 ";" 注释。
     * IPv6 地址允许使用方括号并携带 "%scope" 后缀，保存时会去除这两部分。
     */
    static optional<dns_system_config> from_resolv_conf(const path& file);

    /**
     * @brief 加载当前平台的系统 DNS 配置
     * @return 加载成功返回配置，读取失败或没有可用名称服务器时返回 none
     */
    static optional<dns_system_config> load_platform();

    /**
     * @brief 检测配置来源是否变化并在变化时重新加载
     * @return 配置发生变化并成功重新加载返回 true
     * @note 本函数需要调用方在需要时主动轮询
     */
    bool reload_if_changed();

    /**
     * @brief 解析 sortlist 配置文本
     * @param text sortlist 文本，可包含多个以空白分隔的地址项
     * @return 地址/掩码对列表，非法项被跳过
     */
    static vector<pair<ip_address, ip_address>> parse_sortlist(string_view text);
};

/** @} */ // DNS

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_DNS_DNS_SYSTEM_CONFIG_HPP__
