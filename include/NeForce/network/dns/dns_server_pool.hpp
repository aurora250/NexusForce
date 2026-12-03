#ifndef NEFORCE_NETWORK_DNS_DNS_SERVER_POOL_HPP__
#define NEFORCE_NETWORK_DNS_DNS_SERVER_POOL_HPP__

/**
 * @file dns_server_pool.hpp
 * @brief DNS 上游服务器池与健康管理
 *
 * 维护一组 DNS 上游服务器，跟踪连续失败、成功次数、RTT 指数移动平均与隔离截止时间，并按健康度产生候选列表。
 * 连续失败的服务器会被临时隔离，隔离期满后重新参与选择。
 *
 * 主要功能：
 * - 上游增删与快照
 * - 连续失败隔离与自动恢复
 * - 概率性隔离探测
 * - 基于 RTT EMA 的动态超时
 * - 可选的轮转候选顺序
 * - 线程安全
 *
 * @section dns_server_pool_standards 对齐的国际标准
 * - **IETF RFC 1035 §4.2**：DNS 传输与超时重试
 *   https://www.rfc-editor.org/rfc/rfc1035.html
 * - **IETF RFC 7766**：DNS over TCP 实现要求
 *   https://www.rfc-editor.org/rfc/rfc7766.html
 * - **IETF RFC 8767**：服务陈旧数据期间的可用性考虑
 *   https://www.rfc-editor.org/rfc/rfc8767.html
 */

#include "NeForce/core/numeric/random/mt.hpp"
#include "NeForce/core/sync/mutex.hpp"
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
 * @struct dns_server
 * @brief DNS 上游服务器及其健康状态
 */
struct NEFORCE_API dns_server {
    string address;                           ///< 上游地址
    ports port{ports::dns};                   ///< 上游端口
    uint32_t consecutive_failures{0};         ///< 连续失败次数，成功时清零
    uint64_t successes{0};                    ///< 成功次数，同时表示 RTT 样本数量
    milliseconds rtt_ema{0};                  ///< RTT 指数移动平均，无样本时为 0
    steady_clock::time_point isolation_until; ///< 隔离截止时间，默认值表示未隔离
    steady_clock::time_point last_used;       ///< 最后一次进入候选列表的时间
};

/**
 * @class dns_server_pool
 * @brief DNS 上游服务器池
 *
 * 负责选择可用上游、隔离故障上游并给出每条上游的动态超时建议。
 */
class NEFORCE_API dns_server_pool {
public:
    /**
     * @struct config
     * @brief 服务器池配置
     */
    struct config {
        uint32_t max_failures{3};           ///< 触发隔离的连续失败次数，0 表示禁用隔离
        milliseconds isolation_time{5000};  ///< 隔离持续时间
        double probe_probability{0.1};      ///< 隔离服务器每次被选为探测候选的概率，范围 [0, 1]
        milliseconds min_timeout{250};      ///< 动态超时下界
        milliseconds max_timeout{5000};     ///< 动态超时上界
        milliseconds default_timeout{2000}; ///< 无 RTT 样本时使用的默认超时
        bool rotate{false};                 ///< 是否在每次选择后轮转候选起点
        uint64_t probe_seed{0};             ///< 探测随机源种子，0 表示使用系统随机种子
    };

private:
    size_t find_index(const string& address) const;

    config config_;              ///< 服务器池配置
    mutable mutex mutex_;        ///< 保护服务器状态与随机源
    vector<dns_server> servers_; ///< 服务器列表
    random_mt rng_;              ///< 探测随机源
    size_t rotate_position_{0};  ///< 轮转起点

public:
    dns_server_pool();

    /**
     * @brief 构造函数
     * @param config 服务器池配置
     * @throws value_exception 配置项非法时抛出
     */
    explicit dns_server_pool(config config);

    dns_server_pool(const dns_server_pool&) = delete;
    dns_server_pool& operator=(const dns_server_pool&) = delete;
    dns_server_pool(dns_server_pool&&) = delete;
    dns_server_pool& operator=(dns_server_pool&&) = delete;

    /**
     * @brief 添加/更新一台上游服务器
     * @param address 上游地址
     * @param port 上游端口
     * @throws value_exception 当地址为空时抛出
     */
    void add_server(const string& address, ports port = ports::dns);

    /**
     * @brief 添加/更新一台带初始健康状态的上游服务器
     * @param server 服务器描述
     * @throws value_exception 当地址为空时抛出
     */
    void add_server(const dns_server& server);

    /**
     * @brief 替换全部上游服务器
     * @param addresses 上游地址列表
     * @param port 统一的上游端口
     * @throws value_exception 当任一地址为空时抛出
     * @note 所有既有健康状态都会被丢弃
     */
    void set_servers(const vector<string>& addresses, ports port = ports::dns);

    /**
     * @brief 替换全部上游服务器
     * @param servers 服务器列表
     * @throws value_exception 当任一地址为空时抛出
     */
    void set_servers(const vector<dns_server>& servers);

    /**
     * @brief 产生候选上游列表
     * @return 可用服务器按健康度排序，隔离服务器按探测概率追加在末尾
     * @note 返回的是服务器状态副本，本次返回的服务器 last_used 会被更新
     * @note 健康度依次比较连续失败次数、RTT EMA 与最后使用时间，越健康越靠前
     */
    NEFORCE_NODISCARD vector<dns_server> candidates();

    /**
     * @brief 记录一次查询成功
     * @param address 上游地址
     * @param rtt 本次查询往返时延，负值按 0 处理
     */
    void record_success(const string& address, milliseconds rtt);

    /**
     * @brief 记录一次查询失败
     * @param address 上游地址
     */
    void record_failure(const string& address);

    /**
     * @brief 获取指定上游的建议超时
     * @param address 上游地址
     * @return 无 RTT 样本时为 default_timeout，否则为 5 倍 RTT EMA，每次连续失败再翻倍，最终夹取到 [min_timeout, max_timeout]
     */
    NEFORCE_NODISCARD milliseconds timeout_for(const string& address) const;

    /**
     * @brief 重置全部健康状态
     * @note 保留服务器列表
     */
    void reset() noexcept;

    /**
     * @brief 获取全部服务器的状态快照
     * @return 按添加顺序排列的服务器状态副本
     */
    NEFORCE_NODISCARD vector<dns_server> snapshot() const;

    /**
     * @brief 获取服务器数量
     * @return 池中服务器数量
     */
    NEFORCE_NODISCARD size_t size() const noexcept;

    /**
     * @brief 检查服务器池是否为空
     * @return 为空返回 true
     */
    NEFORCE_NODISCARD bool empty() const noexcept;
};

/** @} */ // DNS

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_DNS_DNS_SERVER_POOL_HPP__
