#ifndef NEFORCE_NETWORK_SMTP_SMTP_QUEUE_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_QUEUE_HPP__

/**
 * @file smtp_queue.hpp
 * @brief SMTP 文件持久化投递队列
 *
 * 将待投递邮件保存为 spool 目录下的独立文件，每封邮件一个文件。
 */

#include "NeForce/core/file/path.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/time/clocks.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/smtp/smtp_client.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

/**
 * @struct smtp_bounce
 * @brief 投递失败退信元数据
 */
struct NEFORCE_API smtp_bounce {
    string original_from;             ///< 原始信封发件人
    vector<string> recipients;        ///< 投递失败的收件人
    string reason;                    ///< 诊断信息
    int status{0};                    ///< SMTP 诊断码，0 表示未知
    system_clock::time_point created; ///< 退信生成时间
};

/**
 * @class smtp_queue
 * @brief SMTP 投递队列
 *
 * 消息以 `&lt;id&gt;.msg` 文件保存在配置的目录中，文件内容为可逆的头部元数据加原始邮件正文。
 * 队列提供入队、枚举、读取、删除以及记录投递尝试等操作。
 *
 * @note 同一进程内请复用同一个实例
 * @warning 队列不是事务性的
 */
class NEFORCE_API smtp_queue {
public:
    /**
     * @struct config
     * @brief SMTP 队列配置
     */
    struct config {
        path directory;                            ///< spool 目录
        uint32_t max_attempts{5};                  ///< 单封邮件最大投递尝试次数，0 表示不限
        seconds retry_interval{60};                ///< 两次投递尝试之间的默认间隔
        byte_size max_message_size{10_MB}; ///< 单封邮件序列化后的最大字节数，0 表示不限
    };

    /**
     * @struct entry
     * @brief 队列条目
     */
    struct entry {
        string id;                           ///< 条目唯一标识，不含扩展名
        string next_hop;                     ///< 计划投递的下一跳主机，空表示重新解析 MX
        uint32_t attempts{0};                ///< 已记录的投递尝试次数
        system_clock::time_point created;    ///< 入队时间
        system_clock::time_point next_retry; ///< 下次可重试时间
        string last_error;                   ///< 最近一次投递失败原因
        smtp_message message;                ///< 被持久化的邮件
        optional<smtp_bounce> bounce;        ///< 退信元数据，普通邮件为空
    };

    /**
     * @struct damage
     * @brief 损坏 spool 文件报告
     */
    struct damage {
        string file;   ///< 损坏文件路径
        string reason; ///< 跳过该文件的原因
    };

    /**
     * @struct statistics
     * @brief 队列统计快照
     */
    struct statistics {
        size_t pending{0};    ///< 当前待投递条目数量
        uint64_t attempts{0}; ///< 所有条目累计记录的投递尝试次数
        uint64_t failures{0}; ///< 至少失败过一次的条目数量
        string last_error;    ///< 最近一次失败条目的诊断信息，无失败时为空
    };

private:
    config config_{};     ///< 队列配置
    mutable mutex mutex_; ///< 串行化本进程内的 spool 访问

    NEFORCE_NODISCARD path entry_path(const string& id) const;
    void ensure_directory() const;
    NEFORCE_NODISCARD string enqueue_entry(entry value);

public:
    smtp_queue();

    smtp_queue(const smtp_queue&) = delete;
    smtp_queue& operator=(const smtp_queue&) = delete;
    smtp_queue(smtp_queue&&) = delete;
    smtp_queue& operator=(smtp_queue&&) = delete;

    /**
     * @brief 构造函数
     * @param cfg 队列配置
     * @throws value_exception 配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     */
    explicit smtp_queue(config cfg);

    /**
     * @brief 设置队列配置
     * @param cfg 新配置
     * @throws value_exception 配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     */
    void set_config(config cfg);

    /**
     * @brief 获取当前配置
     * @return 配置常量引用
     */
    NEFORCE_NODISCARD const config& get_config() const noexcept;

    /**
     * @brief 将邮件写入队列
     * @param message 待投递邮件
     * @param next_hop 计划投递的下一跳主机，空表示由中继重新路由
     * @param id 指定条目 id，空表示自动生成
     * @return 实际使用的条目 id
     * @throws value_exception id 非法、邮件为空或序列化后超过 `max_message_size` 时抛出
     * @throws file_exception spool 文件写入或重命名失败时抛出
     */
    string enqueue(const smtp_message& message, const string& next_hop = "", const string& id = "");

    /**
     * @brief 将投递失败邮件转换为退信并写入队列
     * @param original 原始邮件
     * @param reason 诊断信息
     * @param status SMTP 诊断码，0 表示未知
     * @return 退信条目 id，原始发件人为空时返回空
     * @throws value_exception 序列化后超过 `max_message_size` 时抛出
     * @throws file_exception spool 文件写入或重命名失败时抛出
     */
    string enqueue_bounce(const smtp_message& original, const string& reason, int status = 0);

    /**
     * @brief 查询在指定时刻到期的队列条目
     * @param now 参考时间
     * @param limit 最大返回数量，0 表示不限
     * @return 按 `next_retry` 升序排列的到期条目
     * @throws value_exception 目录配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     */
    NEFORCE_NODISCARD vector<entry> due(system_clock::time_point now, size_t limit = 0);

    /**
     * @brief 列出所有未删除的队列条目
     * @param damaged 可选输出；不为空时写入本次扫描跳过的损坏文件
     * @return 按入队时间升序排列的条目
     * @throws value_exception 目录配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     * @note 已用尽 `max_attempts` 的条目仍会被列出
     */
    NEFORCE_NODISCARD vector<entry> list(vector<damage>* damaged = nullptr);

    /**
     * @brief 获取队列条目数量
     * @return 有效条目数量
     * @throws value_exception 目录配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     * @note 损坏文件不计数
     */
    NEFORCE_NODISCARD size_t size();

    /**
     * @brief 获取队列统计快照
     * @return 待投递数量、累计尝试、失败条目数与最近错误
     * @throws value_exception 目录配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     */
    NEFORCE_NODISCARD statistics stats();

    /**
     * @brief 按 id 读取条目
     * @param id 条目 id
     * @return 找到且解析成功时返回条目，否则返回空
     * @throws value_exception id 非法或目录配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     */
    NEFORCE_NODISCARD optional<entry> load(const string& id);

    /**
     * @brief 按 id 删除条目
     * @param id 条目 id
     * @return 删除成功返回 true；条目不存在返回 false
     * @throws value_exception id 非法或目录配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     */
    bool remove(const string& id);

    /**
     * @brief 记录一次投递尝试
     * @param id 条目 id
     * @param error 本次失败原因
     * @param next_retry 下次可重试时间
     * @return 条目存在且更新成功返回 true
     * @throws value_exception id 非法或目录配置无效时抛出
     * @throws file_exception 目录无法创建或重写失败时抛出
     */
    bool mark_attempt(const string& id, const string& error, system_clock::time_point next_retry);

    /**
     * @brief 获取条目的投递租约
     * @param id 条目 id
     * @param lease 租约时长，必须为正
     * @param now 参考时间
     * @return 成功获取租约返回 true，条目不存在或租约仍被其他调用方持有返回 false
     * @throws value_exception id 非法、租约时长非正或目录配置无效时抛出
     * @throws file_exception 目录无法创建时抛出
     */
    bool claim(const string& id, milliseconds lease, system_clock::time_point now = system_clock::now());

    /**
     * @brief 释放条目的投递租约
     * @param id 条目 id
     * @return 成功释放尚未过期的租约返回 true
     * @throws value_exception id 非法时抛出
     */
    bool release(const string& id);

    /**
     * @brief 原子重写条目
     * @param value 完整条目，`id` 必须有效
     * @return 写入成功返回 true
     * @throws value_exception id 非法或目录配置无效时抛出
     * @throws file_exception 目录无法创建或重写失败时抛出
     */
    bool update(const entry& value);
};

/** @} */ // SMTP

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_QUEUE_HPP__
