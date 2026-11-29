#ifndef NEFORCE_CORE_ASYNC_FUTURE_ADAPTERS_HPP__
#define NEFORCE_CORE_ASYNC_FUTURE_ADAPTERS_HPP__

/**
 * @file adapters.hpp
 * @brief 协程任务与 future / 回调的桥接
 *
 * 提供 as_future / from_future / as_callback，用于在兼容层边界把 task
 * 映射到 future 或完成回调；future 仍是唯一失败即抛的边界。
 */

#include "NeForce/core/async/coroutine/task.hpp"
#include "NeForce/core/async/future/promise.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup FutureAdapters 兼容层适配
 * @brief task 与 future / 回调之间的桥接
 * @{
 */

/// @cond
NEFORCE_BEGIN_INNER__

template <typename T>
task<void> future_runner(task<T> child, shared_ptr<promise<T>> promise) {
    try {
        if constexpr (is_void_v<T>) {
            co_await _NEFORCE move(child);
            promise->set_value();
        } else {
            promise->set_value(co_await _NEFORCE move(child));
        }
    } catch (...) {
        promise->set_exception(current_exception());
    }
}

template <typename T>
task<void> future_result_runner(task<result<T>> child, shared_ptr<promise<T>> promise) {
    try {
        auto outcome = co_await _NEFORCE move(child);
        if (!outcome) {
            promise->set_exception(make_exception_ptr(system_exception(outcome.error())));
            co_return;
        }
        if constexpr (is_void_v<T>) {
            promise->set_value();
        } else {
            promise->set_value(_NEFORCE move(*outcome));
        }
    } catch (...) {
        promise->set_exception(current_exception());
    }
}

template <typename T>
task<void> callback_runner(task<T> child, function<void(error_code, T)> callback) {
    try {
        if constexpr (is_void_v<T>) {
            co_await _NEFORCE move(child);
            callback(error_code{}, T{});
        } else {
            callback(error_code{}, co_await _NEFORCE move(child));
        }
    } catch (const system_exception& e) {
        callback(e.code(), T{});
    } catch (const exception&) {
        callback(make_error_code(errc::io_error), T{});
    } catch (...) {
        callback(make_error_code(errc::io_error), T{});
    }
}

template <typename T>
task<void> callback_result_runner(task<result<T>> child, function<void(error_code, T)> callback) {
    try {
        auto outcome = co_await _NEFORCE move(child);
        if (!outcome) {
            callback(outcome.error(), T{});
            co_return;
        }
        if constexpr (is_void_v<T>) {
            callback(error_code{}, T{});
        } else {
            callback(error_code{}, _NEFORCE move(*outcome));
        }
    } catch (const system_exception& e) {
        callback(e.code(), T{});
    } catch (const exception&) {
        callback(make_error_code(errc::io_error), T{});
    } catch (...) {
        callback(make_error_code(errc::io_error), T{});
    }
}

inline task<void> callback_result_void_runner(task<result<void>> child, function<void(error_code)> callback) {
    try {
        auto outcome = co_await _NEFORCE move(child);
        callback(outcome ? error_code{} : outcome.error());
    } catch (const system_exception& e) {
        callback(e.code());
    } catch (const exception&) {
        callback(make_error_code(errc::io_error));
    } catch (...) {
        callback(make_error_code(errc::io_error));
    }
}

template <typename T>
any_executor adapter_executor(const task<T>& child) {
    auto executor = child.get_executor();
    if (!executor) {
        executor = any_executor(make_inline_executor());
    }
    return executor;
}


struct void_callback_task_runner {
    task<void> child_;
    function<void(error_code)> callback_;

    void_callback_task_runner(task<void> child, function<void(error_code)> callback) :
    child_(move(child)),
    callback_(move(callback)) {}

    task<void> operator()() {
        try {
            co_await move(child_);
            callback_(error_code{});
        } catch (const system_exception& e) {
            callback_(e.code());
        } catch (const exception&) {
            callback_(make_error_code(errc::io_error));
        } catch (...) {
            callback_(make_error_code(errc::io_error));
        }
    }
};

NEFORCE_END_INNER__
/// @endcond


/**
 * @brief 启动任务并把结果映射为 future
 * @tparam T 值类型
 * @param child 任务
 * @return future 对象
 * @note 任务使用自身绑定的执行器，未绑定时使用 inline 执行器
 */
template <typename T, enable_if_t<!is_void_v<T> && !inner::is_result_v<T>, int> = 0>
future<T> as_future(task<T> child) {
    auto state = make_shared<promise<T>>();
    auto result = state->get_future();
    detach(spawn(inner::adapter_executor(child), inner::future_runner<T>(_NEFORCE move(child), _NEFORCE move(state))));
    return result;
}

/**
 * @brief 启动 void 任务并映射为 future
 * @param child 任务
 * @return future 对象
 */
inline future<void> as_future(task<void> child) {
    auto state = make_shared<promise<void>>();
    auto result = state->get_future();
    detach(spawn(inner::adapter_executor(child),
                 inner::future_runner<void>(_NEFORCE move(child), _NEFORCE move(state))));
    return result;
}

/**
 * @brief 启动 result 任务并把错误映射为异常
 * @tparam T 值类型
 * @param child 任务
 * @return future 对象
 */
template <typename T>
future<T> as_future(task<result<T>> child) {
    auto state = make_shared<promise<T>>();
    auto result = state->get_future();
    detach(spawn(inner::adapter_executor(child),
                 inner::future_result_runner<T>(_NEFORCE move(child), _NEFORCE move(state))));
    return result;
}

/**
 * @brief 从 future 创建任务
 * @tparam T 值类型
 * @param source future 对象
 * @return 任务
 * @note deferred future 会在等待线程上阻塞执行
 */
template <typename T>
task<T> from_future(future<T> source) {
    if constexpr (is_void_v<T>) {
        co_await _NEFORCE move(source);
        co_return;
    } else {
        co_return co_await _NEFORCE move(source);
    }
}

/**
 * @brief 启动 void 任务并在完成时调用回调
 * @param child 任务
 * @param callback 完成回调
 */
inline void as_callback(task<void> child, function<void(error_code)> callback) {
    auto executor = inner::adapter_executor(child);
    auto runner = make_task(inner::void_callback_task_runner(move(child), _NEFORCE move(callback)));
    detach(spawn(move(executor), move(runner)));
}

/**
 * @brief 启动任务并在完成时调用回调
 * @tparam T 值类型
 * @param child 任务
 * @param callback 完成回调
 */
template <typename T, enable_if_t<!is_void_v<T> && !inner::is_result_v<T>, int> = 0>
void as_callback(task<T> child, function<void(error_code, T)> callback) {
    auto executor = inner::adapter_executor(child);
    _NEFORCE detach(_NEFORCE spawn(_NEFORCE move(executor),
                                   inner::callback_runner<T>(_NEFORCE move(child), _NEFORCE move(callback))));
}

/**
 * @brief 启动 result 任务并在完成时调用回调
 * @tparam T 值类型
 * @param child 任务
 * @param callback 完成回调
 */
template <typename T, enable_if_t<!is_void_v<T>, int> = 0>
void as_callback(task<result<T>> child, function<void(error_code, T)> callback) {
    auto executor = inner::adapter_executor(child);
    _NEFORCE detach(_NEFORCE spawn(_NEFORCE move(executor),
                                   inner::callback_result_runner<T>(_NEFORCE move(child), _NEFORCE move(callback))));
}

/**
 * @brief 启动 result<void> 任务并在完成时调用回调
 * @param child 任务
 * @param callback 完成回调
 */
inline void as_callback(task<result<void>> child, function<void(error_code)> callback) {
    auto executor = inner::adapter_executor(child);
    detach(spawn(move(executor), inner::callback_result_void_runner(move(child), move(callback))));
}

/** @} */ // FutureAdapters

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_FUTURE_ADAPTERS_HPP__
