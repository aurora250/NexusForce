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

/// @cond
NEFORCE_BEGIN_INNER__

// TODO: why don`t impl them in serial_executor.cpp to hide inner-impl details

struct serial_state {
    any_executor base;             ///< 底层执行器
    mutex lock;                    ///< 保护队列
    bool scheduled{false};         ///< 是否已有泵任务
    deque<function<void()>> queue; ///< 待执行队列

    explicit serial_state(any_executor executor) :
    base(move(executor)) {}
};

inline void serial_pump(const shared_ptr<serial_state>& state) {
    for (;;) {
        function<void()> handler;
        {
            unique_lock<mutex> guard(state->lock);
            if (state->queue.empty()) {
                state->scheduled = false;
                return;
            }
            handler = move(state->queue.front());
            state->queue.pop_front();
        }
        try {
            handler();
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        } catch (...) {
            NEFORCE_REPORT_EXCEPTION(value_exception("unknown exception in serial_executor handler"));
        }
    }
}

inline bool serial_enqueue(const shared_ptr<serial_state>& state, function<void()> handler) {
    bool need_pump = false;
    {
        unique_lock<mutex> guard(state->lock);
        state->queue.push_back(move(handler));
        if (!state->scheduled) {
            state->scheduled = true;
            need_pump = true;
        }
    }
    if (!need_pump) {
        return true;
    }
    if (!state->base.execute([state] { serial_pump(state); })) {
        unique_lock<mutex> guard(state->lock);
        state->scheduled = false;
        return false;
    }
    return true;
}

NEFORCE_END_INNER__
/// @endcond

/**
 * @class serial_executor
 * @brief 串行执行器
 *
 * 串行化 handler；协程级互斥使用 async_mutex。
 */
class NEFORCE_API serial_executor {
public:
    /**
     * @brief 从执行器构造
     * @param base 底层执行器
     */
    explicit serial_executor(any_executor base) :
    state_(make_shared<inner::serial_state>(move(base))) {}

    /**
     * @brief 从事件循环构造
     * @param ctx 事件循环
     */
    explicit serial_executor(reactor& ctx) :
    serial_executor(any_executor(ctx.get_executor())) {}

    /**
     * @brief 投递到队列末尾
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool execute(function<void()> handler) const { return inner::serial_enqueue(state_, move(handler)); }

    /**
     * @brief 投递到队列末尾
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool post(function<void()> handler) const { return execute(move(handler)); }

    /**
     * @brief 尝试同步执行
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool dispatch(function<void()> handler) const { return execute(move(handler)); }

    /**
     * @brief 在指定时间点投递
     * @param when 绝对时间点
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool schedule_at(time_point<steady_clock> when, function<void()> handler) const {
        auto state = state_;
        return state->base.schedule_at(when, [state, handler = move(handler)]() mutable {
            static_cast<void>(inner::serial_enqueue(state, move(handler)));
        });
    }

    /**
     * @brief 检查当前线程是否在底层执行器上下文中
     * @return 是返回 true
     */
    NEFORCE_NODISCARD bool running_in_this_thread() const noexcept {
        return state_ && state_->base.running_in_this_thread();
    }

    /**
     * @brief 获取底层执行器
     * @return 底层执行器
     */
    NEFORCE_NODISCARD any_executor base() const noexcept { return state_ ? state_->base : any_executor{}; }

    /**
     * @brief 获取自身执行器句柄
     * @return 串行执行器句柄
     */
    NEFORCE_NODISCARD any_executor get_executor() const { return any_executor(*this); }

    /**
     * @brief 获取关联的事件循环
     * @return 事件循环引用
     * @warning 底层执行器不是事件循环执行器时行为未定义
     */
    NEFORCE_NODISCARD reactor& context() const { return *state_->base.context(); }

    /**
     * @brief 相等比较
     * @param other 另一执行器
     * @return 同一串行域返回 true
     */
    NEFORCE_NODISCARD bool operator==(const serial_executor& other) const noexcept { return state_ == other.state_; }

    /**
     * @brief 不等比较
     * @param other 另一执行器
     * @return 不相等返回 true
     */
    NEFORCE_NODISCARD bool operator!=(const serial_executor& other) const noexcept { return !(*this == other); }

private:
    shared_ptr<inner::serial_state> state_; ///< 串行域状态
};

/** @} */ // SerialExecutor

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_EXECUTION_SERIAL_EXECUTOR_HPP__
