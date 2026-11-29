#ifndef NEFORCE_CORE_ASYNC_COROUTINE_POOL_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_POOL_HPP__

/**
 * @file pool.hpp
 * @brief 线程池协程桥接
 *
 * 把可调用对象投递到 thread_pool 执行，并以 result<T> 返回结果。
 * 执行器与协程层保持解耦，计算任务不阻塞事件循环线程。
 */

#include "NeForce/core/async/coroutine/task.hpp"
#include "NeForce/core/async/execution/thread_pool.hpp"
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

template <typename T>
struct pool_state {
    coroutine_handle<> continuation; ///< 等待方协程
    atomic<int> phase{0};            ///< 0 等待，1 已挂起，2 已完成，3 写入中
    error_code error;                ///< 错误
    optional<T> value;               ///< 结果

    void complete(T result) noexcept {
        int expected = 0;
        if (phase.compare_exchange_strong(expected, 3, memory_order_acq_rel)) {
            value = _NEFORCE move(result);
            phase.store(2, memory_order_release);
            return;
        }
        if (expected == 1) {
            value = _NEFORCE move(result);
            phase.store(2, memory_order_release);
            if (continuation) {
                continuation.resume();
            }
        }
    }

    void fail(const error_code ec) noexcept {
        int expected = 0;
        if (phase.compare_exchange_strong(expected, 3, memory_order_acq_rel)) {
            error = ec;
            phase.store(2, memory_order_release);
            return;
        }
        if (expected == 1) {
            error = ec;
            phase.store(2, memory_order_release);
            if (continuation) {
                continuation.resume();
            }
        }
    }
};

template <>
struct pool_state<void> {
    coroutine_handle<> continuation; ///< 等待方协程
    atomic<int> phase{0};            ///< 0 等待，1 已挂起，2 已完成，3 写入中
    error_code error;                ///< 错误

    void complete() noexcept {
        int expected = 0;
        if (phase.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
            return;
        }
        expected = 1;
        if (phase.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
            if (continuation) {
                continuation.resume();
            }
        }
    }

    void fail(const error_code ec) noexcept {
        int expected = 0;
        if (phase.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
            error = ec;
            return;
        }
        expected = 1;
        if (phase.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
            error = ec;
            if (continuation) {
                continuation.resume();
            }
        }
    }
};


template <typename F>
class pool_awaiter {
public:
    using value_type = invoke_result_t<F>;

private:
    thread_pool* pool_;
    F function_;
    shared_ptr<pool_state<value_type>> state_;

public:
    pool_awaiter(thread_pool& pool, F function) :
    pool_(&pool),
    function_(_NEFORCE move(function)) {}

    pool_awaiter(const pool_awaiter&) = delete;
    pool_awaiter& operator=(const pool_awaiter&) = delete;

    ~pool_awaiter() {
        if (state_) {
            int expected = 1;
            state_->phase.compare_exchange_strong(expected, 3);
        }
    }

    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> continuation) {
        state_ = make_shared<pool_state<value_type>>();
        state_->continuation = continuation;

        try {
            pool_->submit_task([state = state_, function = _NEFORCE move(function_)]() mutable {
                try {
                    if constexpr (is_void_v<value_type>) {
                        function();
                        state->complete();
                    } else {
                        state->complete(function());
                    }
                } catch (const system_exception& e) {
                    state->fail(e.code());
                } catch (const exception&) {
                    state->fail(make_error_code(errc::io_error));
                } catch (...) {
                    state->fail(make_error_code(errc::io_error));
                }
            });
        } catch (const system_exception& e) {
            state_->fail(e.code());
            return false;
        } catch (const exception&) {
            state_->fail(make_error_code(errc::io_error));
            return false;
        } catch (...) {
            state_->fail(make_error_code(errc::io_error));
            return false;
        }

        int expected = 0;
        if (state_->phase.compare_exchange_strong(expected, 1, memory_order_acq_rel)) {
            return true;
        }
        while (state_->phase.load(memory_order_acquire) == 3) {
        }
        return false;
    }

    result<value_type> await_resume() {
        if (state_->phase.load(memory_order_acquire) != 2) {
            return unexpected(make_error_code(errc::operation_canceled));
        }
        if (state_->error) {
            return unexpected(state_->error);
        }
        if constexpr (is_void_v<value_type>) {
            return result<void>{};
        } else {
            return _NEFORCE move(*state_->value);
        }
    }
};

NEFORCE_END_INNER__
/// @endcond


/**
 * @brief 在线程池上执行可调用对象
 * @tparam F 可调用类型
 * @param pool 线程池
 * @param function 要执行的可调用对象
 * @return 可调用对象的返回结果，或错误
 */
template <typename F>
auto on_pool(thread_pool& pool, F function) -> task<result<invoke_result_t<F>>> {
    co_return co_await inner::pool_awaiter<decay_t<F>>(pool, _NEFORCE move(function));
}

/** @} */ // Coroutine

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_COROUTINE_POOL_HPP__
