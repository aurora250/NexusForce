#ifndef NEFORCE_CORE_IO_IO_ERROR_HPP__
#define NEFORCE_CORE_IO_IO_ERROR_HPP__

/**
 * @file io_error.hpp
 * @brief I/O 错误码与结果类型
 *
 * 所有同步/异步读写接口使用 io_result<T> 表达结果。
 */

#include "NeForce/core/exception/error_code.hpp"
#include "NeForce/core/time/clocks.hpp"
#include "NeForce/core/utility/expected.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup IOError I/O 错误
 * @brief I/O 错误与截止时间
 * @{
 */

/**
 * @enum io_errc
 * @brief I/O 操作错误码
 */
enum class io_errc : int32_t {
    end_of_stream = 1, ///< 对端正常关闭
    would_block,       ///< 非阻塞模式下当前无法推进
    interrupted,       ///< 被信号中断且无法自动重试
    timed_out,         ///< 超过截止时间
    canceled,          ///< 被取消
    broken_pipe,       ///< 对端已关闭
    not_open,          ///< 对象未打开
    invalid_argument,  ///< 参数非法
    message_too_large, ///< 超过消息/缓冲上限
    no_progress,       ///< 写入无法推进
    protocol_error,    ///< 协议格式错误
    unexpected_eof     ///< 整读过程中对端提前关闭
};

/**
 * @brief 获取 I/O 错误类别
 * @return 错误类别引用
 */
NEFORCE_API const error_category& io_category() noexcept;

/**
 * @brief 构造 I/O 错误码
 * @param e I/O 错误枚举
 * @return 错误码
 */
inline error_code make_error_code(const io_errc e) noexcept {
    return error_code(static_cast<int32_t>(e), io_category());
}


/**
 * @brief 统一 I/O 结果类型
 * @tparam T 成功值类型
 */
template <typename T>
using io_result = expected<T, error_code>;

/**
 * @brief I/O 截止时间
 * @note 默认构造表示不设截止时间
 */
using io_deadline = steady_clock::time_point;

/**
 * @brief 检查截止时间是否已到
 * @param deadline 截止时间
 * @return 已到或已过返回 true；未设置返回 false
 */
NEFORCE_NODISCARD inline bool deadline_expired(const io_deadline deadline = {}) noexcept {
    return deadline != io_deadline{} && steady_clock::now() >= deadline;
}

/** @} */ // IOError

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_IO_IO_ERROR_HPP__
