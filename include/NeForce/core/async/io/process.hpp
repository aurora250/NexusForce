#ifndef NEFORCE_CORE_ASYNC_IO_PROCESS_HPP__
#define NEFORCE_CORE_ASYNC_IO_PROCESS_HPP__

/**
 * @file process.hpp
 * @brief 进程事件的协程适配
 *
 * 以轮询方式等待进程退出，不额外创建线程，取消时返回 operation_canceled。
 */

#include "NeForce/core/system/process.hpp"
#ifdef NEFORCE_STANDARD_20
#    include "NeForce/core/async/coroutine/task.hpp"
#    include "NeForce/core/async/coroutine/timer.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup AsyncIO 异步I/O
 * @brief 异步 I/O 组件
 * @{
 */

/**
 * @brief 等待进程退出
 * @param proc 进程对象
 * @param interval 轮询间隔
 * @return 退出码，或取消/等待错误
 */
inline task<result<int>> watch_process(process& proc, const milliseconds interval = milliseconds(30)) {
    while (proc.is_running()) {
        co_await sleep_for(interval);
        if (co_await cancellation_probe{}) {
            co_return unexpected(make_cancellation_error());
        }
    }
    try {
        co_return proc.wait(-1);
    } catch (const system_exception& e) {
        co_return unexpected(e.code());
    }
}

/** @} */ // AsyncIO

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_IO_PROCESS_HPP__
