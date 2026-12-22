#ifndef NEFORCE_CORE_FILE_ROTATING_FILE_HPP__
#define NEFORCE_CORE_FILE_ROTATING_FILE_HPP__

/**
 * @file rotating_file.hpp
 * @brief 按大小轮转的原始文件写入器
 *
 * 面向 NDJSON、CSV 等数据文件，不依赖日志事件或格式化器。
 * 支持按大小轮转、日期命名与按轮转策略回调触发轮转，并可选择异步清理旧文件。
 */

#include "NeForce/core/file/file.hpp"
#include "NeForce/core/file/path.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/typeinfo/types.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup File 文件
 * @{
 */

/**
 * @class rotating_file
 * @brief 按大小轮转的原始文件写入器
 *
 * `rollover` 在轮转时把当前 `base` 改名为 `.1`，历史文件依次后移，
 * 因此 `base` 永远是当前文件；`indexed` 则保留 `base`，在新文件
 * `base.N` 中继续写入。
 *
 * @note `max_bytes` 只限制单次记录之间的边界；单条记录超过上限时仍会完整写入。
 * @note `max_files` 统计的是除当前文件以外的历史文件数。
 * @warning 该类不是线程安全的；多个线程写入同一实例需要调用方加锁。
 */
class NEFORCE_API rotating_file {
public:
    /**
     * @enum naming
     * @brief 轮转后的文件命名方式
     */
    enum class naming : uint8_t {
        rollover, ///< base -> .1 -> .2 ...，base 始终是当前文件
        indexed,  ///< 轮转后写 base.N，N 单调递增
        dated,    ///< base[.date][.index]，日期变化时索引归零
    };

    /**
     * @struct options
     * @brief 轮转文件配置
     */
    struct options {
        uint64_t max_bytes{0};                                         ///< 单文件字节上限，0 表示不限制
        size_t max_files{0};                                           ///< 保留的历史文件数，0 表示不限制
        rotating_file::naming naming{rotating_file::naming::rollover}; ///< 轮转命名方式
        bool append{true};                                             ///< 是否追加已有当前文件
        bool async_cleanup{false};              ///< 运行期轮转后的过期文件清理是否异步；构造阶段始终同步清理
        bool max_files_includes_current{false}; ///< max_files 是否包含当前文件
        bool append_rotated{false};             ///< 轮转后打开新文件时是否追加已有内容
        bool reopen_if_missing{false};          ///< 每次写入前若当前文件不存在则重新打开

        /**
         * @brief 日期命名提供器
         * @return 日期后缀，空字符串表示不添加日期
         */
        function<string()> date_provider;

        /**
         * @brief 写入前轮转策略回调
         * @param current 当前字节数
         * @param write 本次写入字节数
         * @return 返回 true 触发轮转
         */
        function<bool(uint64_t current, uint64_t write)> rotation_policy;

        /**
         * @brief 清理失败回调
         * @param pth 失败路径
         * @param is_async 是否异步清理
         * @note 同步清理时抛出异常将向上传播
         */
        function<void(const path& pth, bool is_async)> cleanup_error_handler;
    };


    /**
     * @brief 构造轮转文件
     * @param file 当前文件路径
     * @param opts 轮转配置
     * @throws file_exception 文件无法创建或打开时抛出
     */
    rotating_file(path file, rotating_file::options opts);

    ~rotating_file() = default;

    rotating_file(const rotating_file&) = delete;
    rotating_file& operator=(const rotating_file&) = delete;

    /**
     * @brief 写入原始数据
     * @param data 数据
     * @return 成功返回 true
     */
    bool write(string_view data);

    /**
     * @brief 刷新文件缓冲区
     * @return 成功返回 true
     */
    bool flush();

    /**
     * @brief 立即轮转一次
     * @return 成功返回 true
     */
    bool rotate();

    /**
     * @brief 当前文件已写入字节数
     * @return 字节数
     */
    NEFORCE_NODISCARD uint64_t size() const noexcept;

    /**
     * @brief 当前文件路径
     * @return 路径
     */
    NEFORCE_NODISCARD const path& current_path() const noexcept;

private:
    path base_path_;
    path current_path_;
    rotating_file::options options_;
    file file_;
    string current_date_;
    size_t current_index_ = 0;
    uint64_t size_ = 0;

    NEFORCE_NODISCARD path path_for(size_t index) const;
    NEFORCE_NODISCARD vector<size_t> rotated_indices() const;
    NEFORCE_NODISCARD vector<path> history_paths() const;

    bool open_at(size_t index, bool truncate);
    void cleanup_old_files(bool async);
    void cleanup_dated_files(bool async);
    void cleanup_legacy_files(bool async);
    void remove_stale_files(vector<path> files, bool async);
    void report_cleanup_failure(const path& target, bool async);
    bool rotate_rollover();
    bool rotate_indexed();
    bool rotate_dated();
};

/** @} */ // File

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_FILE_ROTATING_FILE_HPP__
