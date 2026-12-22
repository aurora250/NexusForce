#ifndef NEFORCE_LOGGING_FILE_SINK_HPP__
#define NEFORCE_LOGGING_FILE_SINK_HPP__

/**
 * @file file_sink.hpp
 * @brief 日志文件输出目标
 *
 * 支持：
 * - 按大小轮转
 * - 按日期轮转
 * - max_files 保留策略
 * - 自动创建父目录
 */

#include "NeForce/core/file/rotating_file.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/logging/log_sink.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Logging 日志系统
 * @{
 */

/**
 * @class file_sink
 * @brief 文件日志输出目标
 *
 * 文件名格式：basename[.date][.index]
 * 例如：app.log.2026-05-28.3
 */
class NEFORCE_API file_sink final : public log_sink {
private:
    mutex mutex_;                 ///< 写文件互斥锁
    string current_date_;         ///< 当前日期字符串
    string format_buffer_;        ///< 格式化输出复用缓冲区
    seconds last_date_check_{-1}; ///< 上次检查日期的秒数
    bool enable_date_rotation_;   ///< 是否启用日期轮转
    rotating_file writer_;        ///< 轮转文件写入器

    NEFORCE_NODISCARD rotating_file::options make_rotating_options(byte_size max_file_size, size_t max_files,
                                                                   bool enable_external_removal_check);

public:
    /**
     * @brief 构造文件输出目标
     * @param filename 基础文件名
     * @param max_file_size 文件大小上限
     * @param enable_date_rotation 是否启用日期轮转
     * @param max_files 最大保留文件数，0 为无限制
     * @param enable_external_removal_check 是否每次写入检查文件被外部删除并重建
     */
    explicit file_sink(path filename, byte_size max_file_size = 10_MB, bool enable_date_rotation = true,
                       size_t max_files = 0, bool enable_external_removal_check = true);

    ~file_sink() override;

    /**
     * @brief 输出日志到文件
     * @param event 日志事件
     *
     * 写入前检查日期轮转和大小轮转条件。
     */
    void log(const log_event& event) override;

    /**
     * @brief 刷新文件缓冲区到磁盘
     */
    void flush() override;

    /**
     * @return 始终为 true，文件写入内部已同步
     */
    NEFORCE_NODISCARD bool is_thread_safe() const noexcept override { return true; }
};

/** @} */ // Logging

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_LOGGING_FILE_SINK_HPP__
