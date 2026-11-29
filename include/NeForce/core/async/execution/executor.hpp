#ifndef NEFORCE_CORE_ASYNC_EXECUTION_EXECUTOR_HPP__
#define NEFORCE_CORE_ASYNC_EXECUTION_EXECUTOR_HPP__

/**
 * @file executor.hpp
 * @brief 执行器概念与内联执行器
 */

#include "NeForce/core/async/execution/work_guard.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup Executor 执行器
 * @brief 多态执行器抽象
 * @{
 */

/**
 * @brief 向执行器投递 handler
 * @tparam Executor 执行器类型
 * @param ex 执行器
 * @param handler 要执行的 handler
 *
 * 统一的 post 语义，handler 在 ex 的上下文中异步执行。
 */
template <typename Executor>
void post(Executor& ex, function<void()> handler) {
    ex.execute(move(handler));
}


/**
 * @class inline_executor
 * @brief 在调用线程上同步执行
 *
 * execute 立即执行 handler；不支持定时。
 */
class inline_executor {
public:
    /**
     * @brief 立即执行 handler
     * @param handler 要执行的回调
     * @return 恒为 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool execute(function<void()> handler) const {
        handler();
        return true;
    }

    /**
     * @brief 不支持定时
     * @return 恒为 false
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool schedule_at(time_point<steady_clock> /*unused*/, function<void()> /*unused*/) const { return false; }

    /**
     * @brief 始终在调用线程执行
     * @return 恒为 true
     */
    NEFORCE_NODISCARD bool running_in_this_thread() const noexcept { return true; }

    /**
     * @brief 无存活计数
     * @return 空句柄
     */
    NEFORCE_NODISCARD work_handle acquire_work() const { return {}; }
};

/**
 * @brief 获取进程级内联执行器
 * @return 内联执行器引用
 */
NEFORCE_API inline_executor& make_inline_executor() noexcept;


/// @cond
NEFORCE_BEGIN_INNER__
template <typename T, typename = void>
struct __is_executor_impl : false_type {};

template <typename T>
struct __is_executor_impl<T, void_t<decltype(declval<T&>().execute(declval<function<void()>>()))>> : true_type {};
NEFORCE_END_INNER__
/// @endcond

/**
 * @brief 判断类型是否为执行器
 * @tparam T 待检测类型
 */
template <typename T>
struct is_executor : inner::__is_executor_impl<decay_t<T>> {};

/**
 * @var is_executor_v
 * @brief is_executor的便捷变量模板
 */
template <typename T>
NEFORCE_INLINE17 constexpr bool is_executor_v = is_executor<T>::value;

/** @} */ // Executor

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_EXECUTION_EXECUTOR_HPP__
