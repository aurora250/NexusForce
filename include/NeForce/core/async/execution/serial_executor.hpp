#ifndef NEFORCE_CORE_ASYNC_EXECUTION_SERIAL_EXECUTOR_HPP__
#define NEFORCE_CORE_ASYNC_EXECUTION_SERIAL_EXECUTOR_HPP__

/**
 * @file serial_executor.hpp
 * @brief 串行执行器
 *
 * 包装任意执行器，保证投递到它的 handler 不并发执行。
 */

#include "NeForce/core/async/execution/any_executor.hpp"
#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/container/deque.hpp"
#include "NeForce/core/exception/exception_ptr.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup SerialExecutor 串行执行器
 * @brief 无并发的串行执行
 * @{
 */

/**
 * @class serial_executor
 * @brief 串行执行器
 *
 * 串行化 handler。
 */
class NEFORCE_API serial_executor {
public:
    /**
     * @brief 从执行器构造
     * @param base 底层执行器
     */
    explicit serial_executor(any_executor base);

    /**
     * @brief 从事件循环构造
     * @param ctx 事件循环
     */
    explicit serial_executor(reactor& ctx);

    /**
     * @brief 投递到队列末尾
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool execute(function<void()> handler) const;

    /**
     * @brief 投递到队列末尾
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool post(function<void()> handler) const;

    /**
     * @brief 尝试同步执行
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool dispatch(function<void()> handler) const;

    /**
     * @brief 在指定时间点投递
     * @param when 绝对时间点
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool schedule_at(time_point<steady_clock> when, function<void()> handler) const;

    /**
     * @brief 检查当前线程是否在底层执行器上下文中
     * @return 是返回 true
     */
    NEFORCE_NODISCARD bool running_in_this_thread() const noexcept;

    /**
     * @brief 获取底层执行器
     * @return 底层执行器
     */
    NEFORCE_NODISCARD any_executor base() const noexcept;

    /**
     * @brief 获取自身执行器句柄
     * @return 串行执行器句柄
     */
    NEFORCE_NODISCARD any_executor get_executor() const;

    /**
     * @brief 获取关联的事件循环
     * @return 事件循环引用
     * @warning 底层执行器不是事件循环执行器时行为未定义
     */
    NEFORCE_NODISCARD reactor& context() const;

    /**
     * @brief 相等比较
     * @param other 另一执行器
     * @return 同一串行域返回 true
     */
    NEFORCE_NODISCARD bool operator==(const serial_executor& other) const noexcept;

    /**
     * @brief 不等比较
     * @param other 另一执行器
     * @return 不相等返回 true
     */
    NEFORCE_NODISCARD bool operator!=(const serial_executor& other) const noexcept { return !(*this == other); }

private:
    struct serial_state;
    shared_ptr<serial_state> state_; ///< 串行域状态

    static void serial_pump(const shared_ptr<serial_state>& state);
    static void serial_schedule(const shared_ptr<serial_state>& state);
    static bool serial_enqueue(const shared_ptr<serial_state>& state, function<void()> handler);
};

/**
 * @brief 创建串行执行器
 * @param base 底层执行器
 * @return 新的串行执行器
 */
NEFORCE_INLINE17 serial_executor strand(any_executor base) { return serial_executor(_NEFORCE move(base)); }

/** @} */ // SerialExecutor

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_EXECUTION_SERIAL_EXECUTOR_HPP__
