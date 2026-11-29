#ifndef NEFORCE_CORE_ASYNC_COROUTINE_TIMER_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_TIMER_HPP__

/**
 * @file timer.hpp
 * @brief 协程定时与让出
 *
 * 提供 `co_await sleep_for()` / `co_await sleep_until()` / `co_await yield()`；
 * 定时通过任务绑定的执行器的 schedule_at 实现，不额外创建线程。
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

/**
 * @class sleep_awaiter
 * @brief 定时等待器
 *
 * 到期或任务被取消时恢复协程；被取消时 `await_resume` 静默返回，由调用方检查任务状态。
 */
class sleep_awaiter {
public:
    using value_type = unit;               ///< select 结果占位类型
    static constexpr bool is_read = false; ///< 非 channel 读操作

private:
    struct timer_state {
        atomic<int> status_{0};              ///< 0 等待，1 到期，2 取消
        atomic<int> phase_{0};               ///< 0 未挂起，1 已挂起，2 已完成，3 已放弃
        coroutine_handle<> handle_{nullptr}; ///< 等待中的协程

        void fire() noexcept {
            int expected = 0;
            if (phase_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
                status_.store(1, memory_order_release);
                return;
            }
            if (expected == 1 && phase_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
                status_.store(1, memory_order_release);
                if (handle_) {
                    handle_.resume();
                }
            }
        }

        void cancel() noexcept {
            int expected = 0;
            if (phase_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
                status_.store(2, memory_order_release);
                return;
            }
            if (expected == 1 && phase_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
                status_.store(2, memory_order_release);
                if (handle_) {
                    handle_.resume();
                }
            }
        }

        NEFORCE_NODISCARD bool cancelled() const noexcept { return status_.load(memory_order_acquire) == 2; }
    };

    time_point<steady_clock> when_; ///< 到期时间点
    shared_ptr<timer_state> state_; ///< 定时状态
    cancellation_slot slot_;        ///< 取消槽
    bool failed_{false};            ///< 是否无可用执行器

public:
    /**
     * @brief 构造等待器
     * @param when 到期时间点
     */
    explicit sleep_awaiter(const time_point<steady_clock> when) :
    when_(when) {}

    ~sleep_awaiter() {
        if (state_) {
            int expected = 1;
            state_->phase_.compare_exchange_strong(expected, 3, memory_order_acq_rel);
        }
    }

    /**
     * @brief 获取到期时间点
     * @return 到期时间点
     */
    NEFORCE_NODISCARD time_point<steady_clock> when() const noexcept { return when_; }

    /**
     * @brief 已到期无需挂起
     * @return 已到期返回 true
     */
    NEFORCE_NODISCARD bool await_ready() const noexcept { return when_ <= steady_clock::now(); }

    /**
     * @brief 在执行器上登记定时
     * @tparam Promise 等待方 promise 类型
     * @param handle 等待方协程句柄
     * @return 需要挂起返回 true
     * @note 没有绑定执行器或执行器不支持定时时返回 false
     */
    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> handle) {
        auto& promise = handle.promise();
        auto executor = promise.get_executor();
        if (!executor) {
            failed_ = true;
            return false;
        }
        state_ = make_shared<timer_state>();
        state_->handle_ = handle;
        slot_ = promise.make_cancellation_slot();
        if (slot_.has_slot()) {
            slot_.assign([state = state_] { state->cancel(); });
        }
        if (!executor.schedule_at(when_, [state = state_] { state->fire(); })) {
            failed_ = true;
            state_.reset();
            return false;
        }
        int expected = 0;
        return state_->phase_.compare_exchange_strong(expected, 1, memory_order_acq_rel);
    }

    /**
     * @brief 恢复执行
     * @throws system_exception 没有可用执行器时抛出 async_error::no_running_executor
     */
    void await_resume() const {
        if (failed_) {
            NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(async_error::no_running_executor)));
        }
    }
};

/**
 * @brief 休眠指定时长
 * @param duration 时长
 * @return 可等待的定时器
 */
inline sleep_awaiter sleep_for(const milliseconds duration) { return sleep_awaiter(steady_clock::now() + duration); }

/**
 * @brief 休眠到指定时间点
 * @param when 到期时间点
 * @return 可等待的定时器
 */
inline sleep_awaiter sleep_until(const time_point<steady_clock> when) { return sleep_awaiter(when); }


/**
 * @class yield_awaiter
 * @brief 让出执行权的等待器
 */
class yield_awaiter {
private:
    any_executor executor_; ///< 显式绑定的执行器

public:
    /**
     * @brief 默认构造，使用当前任务的执行器
     */
    yield_awaiter() = default;

    /**
     * @brief 绑定执行器
     * @param executor 要投递到的执行器
     * @return 自身引用
     */
    yield_awaiter& on(any_executor executor) noexcept {
        executor_ = move(executor);
        return *this;
    }

    /**
     * @brief 总是挂起
     * @return 恒为 false
     */
    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    /**
     * @brief 把当前协程重新投递到执行器
     * @tparam Promise 等待方 promise 类型
     * @param handle 当前协程句柄
     * @return 已投递返回 true
     */
    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> handle) const {
        auto executor = executor_ ? executor_ : handle.promise().get_executor();
        if (!executor || executor == any_executor(make_inline_executor())) {
            return false;
        }
        return executor.execute([handle] { handle.resume(); });
    }

    void await_resume() const noexcept {}
};


/**
 * @brief 让出执行权
 * @return 可等待的让出器
 */
inline yield_awaiter yield() { return yield_awaiter{}; }


/**
 * @struct cancellation_probe
 * @brief 不挂起地读取当前任务的取消状态
 */
struct cancellation_probe {
    bool cancelled_{false};

    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> handle) noexcept {
        cancelled_ = handle.promise().get_cancellation_slot().is_cancelled();
        return false;
    }

    NEFORCE_NODISCARD bool await_resume() const noexcept { return cancelled_; }
};

/** @} */ // Coroutine

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_COROUTINE_TIMER_HPP__
