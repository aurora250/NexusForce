#ifndef NEFORCE_CORE_ASYNC_COROUTINE_SYNC_AWAIT_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_SYNC_AWAIT_HPP__

/**
 * @file sync_await.hpp
 * @brief 同步驱动任意等待器
 *
 * 把任意 awaitable 包装成内联任务并交给 sync_wait，用于在阻塞边界上驱动遗留的 awaitable 对象。
 */

#include "NeForce/core/async/coroutine/task.hpp"
#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @addtogroup Coroutine 协程
 * @{
 */

/// @cond
NEFORCE_BEGIN_INNER__

template <typename Awaitable>
task<decay_t<decltype(declval<Awaitable&>().await_resume())>> sync_await_impl(Awaitable awaitable) {
    using result_type = decay_t<decltype(declval<Awaitable&>().await_resume())>;
    if constexpr (is_void_v<result_type>) {
        co_await _NEFORCE move(awaitable);
        co_return;
    } else {
        co_return co_await _NEFORCE move(awaitable);
    }
}

NEFORCE_END_INNER__
/// @endcond


/**
 * @brief 同步驱动一个等待器
 * @tparam Awaitable 等待器类型
 * @param awaitable 等待器
 * @return 等待器结果
 * @note 只能在没有执行器上下文的线程上调用
 */
template <typename Awaitable>
auto sync_await(Awaitable&& awaitable) {
    return _NEFORCE sync_wait(inner::sync_await_impl<decay_t<Awaitable>>(_NEFORCE forward<Awaitable>(awaitable)));
}

/** @} */ // Coroutine

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_COROUTINE_SYNC_AWAIT_HPP__
