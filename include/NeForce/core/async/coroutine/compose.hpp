#ifndef NEFORCE_CORE_ASYNC_COROUTINE_COMPOSE_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_COMPOSE_HPP__

/**
 * @file compose.hpp
 * @brief 协程组合
 *
 * 提供并发 when_all / when_any、timeout 与 sync_await；组合函数在当前任务的
 * 执行器上并发启动子任务，失败时取消其余子任务并等待它们退出。
 */

#include "NeForce/core/config/c++config.hpp"
#ifdef NEFORCE_STANDARD_20
#    include "NeForce/core/async/coroutine/cancellation.hpp"
#    include "NeForce/core/async/coroutine/task.hpp"
#    include "NeForce/core/async/coroutine/timer.hpp"
#    include "NeForce/core/async/execution/any_executor.hpp"
#    include "NeForce/core/exception/errc.hpp"
#    include "NeForce/core/memory/shared_ptr.hpp"
#    include "NeForce/core/sync/mutex.hpp"
#    include "NeForce/core/utility/tuple.hpp"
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
struct when_all_value {
    using type = T;
};

template <>
struct when_all_value<void> {
    using type = unit;
};

template <typename T>
using when_all_value_t = typename when_all_value<T>::type;


struct current_executor {
    any_executor executor_;

    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> handle) noexcept {
        executor_ = handle.promise().get_executor();
        return false;
    }

    NEFORCE_NODISCARD any_executor await_resume() noexcept { return _NEFORCE move(executor_); }
};

struct one_shot_event {
    mutex m_;
    bool set_{false};
    coroutine_handle<> waiter_;

    void set() {
        coroutine_handle<> waiter{};
        {
            unique_lock<mutex> guard(m_);
            if (set_) {
                return;
            }
            set_ = true;
            waiter = waiter_;
            waiter_ = nullptr;
        }
        if (waiter) {
            waiter.resume();
        }
    }

    NEFORCE_NODISCARD bool await_ready() {
        unique_lock<mutex> guard(m_);
        return set_;
    }

    bool await_suspend(coroutine_handle<> handle) {
        unique_lock<mutex> guard(m_);
        if (set_) {
            return false;
        }
        waiter_ = handle;
        return true;
    }

    void await_resume() const noexcept {}
};


struct when_all_state {
    mutex m_;
    bool has_error_{false};
    error_code error_;
    exception_ptr exception_;
    cancellation_source* source_{nullptr};

    void record_error(const error_code ec) {
        unique_lock<mutex> guard(m_);
        if (!has_error_) {
            has_error_ = true;
            error_ = ec;
        }
    }

    void record_exception(const exception_ptr& e) {
        unique_lock<mutex> guard(m_);
        if (!exception_) {
            exception_ = e;
        }
    }

    NEFORCE_NODISCARD bool failed() {
        unique_lock<mutex> guard(m_);
        return has_error_ || exception_ != nullptr;
    }

    void cancel() {
        if (source_ != nullptr) {
            source_->cancel();
        }
    }
};

template <size_t I, typename Tuple, typename V>
task<void> when_all_one(Tuple& started, when_all_state& state, when_all_value_t<V>* slot) {
    try {
        if constexpr (is_void_v<V>) {
            co_await _NEFORCE move(_NEFORCE get<I>(started));
            *slot = unit{};
        } else if constexpr (is_result_v<V>) {
            V value = co_await _NEFORCE move(_NEFORCE get<I>(started));
            if (!value) {
                state.record_error(value.error());
            }
            *slot = _NEFORCE move(value);
        } else {
            *slot = co_await _NEFORCE move(_NEFORCE get<I>(started));
        }
    } catch (...) {
        state.record_exception(current_exception());
    }
}

template <size_t I, size_t N, typename Tuple, typename Results>
task<void> when_all_seq(Tuple& started, when_all_state& state, Results& results) {
    if constexpr (I < N) {
        using child_type = decay_t<decltype(_NEFORCE get<I>(started))>;
        using value_type = typename child_type::promise_type::value_type;
        co_await when_all_one<I, Tuple, value_type>(started, state, &_NEFORCE get<I>(results));
        if (state.failed()) {
            state.cancel();
        }
        co_await when_all_seq<I + 1, N>(started, state, results);
    }
    co_return;
}


struct when_any_state {
    atomic<int> winner_{-1};
    one_shot_event event_;
    cancellation_source* source_{nullptr};

    void arrive(const int index) {
        int expected = -1;
        if (winner_.compare_exchange_strong(expected, index, memory_order_acq_rel)) {
            if (source_ != nullptr) {
                source_->cancel();
            }
            event_.set();
        }
    }
};

template <typename T>
task<void> when_any_runner(task<T> child, shared_ptr<when_any_state> state, int index) {
    try {
        co_await _NEFORCE move(child);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
    }
    state->arrive(index);
}


template <typename T>
struct timeout_state {
    mutex m_;
    one_shot_event event_;
    bool done_{false};
    bool timed_out_{false};
    optional<result<T>> value_{};
    exception_ptr exception_;

    void complete(optional<result<T>> value) {
        {
            unique_lock<mutex> guard(m_);
            if (done_) {
                return;
            }
            done_ = true;
            value_ = _NEFORCE move(value);
        }
        event_.set();
    }

    void complete_exception(const exception_ptr& e) {
        {
            unique_lock<mutex> guard(m_);
            if (done_) {
                return;
            }
            done_ = true;
            exception_ = e;
        }
        event_.set();
    }

    void expire(cancellation_source& source) {
        {
            unique_lock<mutex> guard(m_);
            if (done_) {
                return;
            }
            done_ = true;
            timed_out_ = true;
        }
        source.cancel();
        event_.set();
    }
};

template <typename T>
task<void> timeout_task_runner(task<T> child, shared_ptr<timeout_state<T>> state) {
    try {
        optional<result<T>> value;
        if constexpr (is_void_v<T>) {
            co_await _NEFORCE move(child);
            value.emplace(result<void>{});
        } else {
            value.emplace(result<T>{co_await _NEFORCE move(child)});
        }
        state->complete(_NEFORCE move(value));
    } catch (...) {
        state->complete_exception(current_exception());
    }
}

template <typename T>
task<void> timeout_sleep_runner(milliseconds duration, shared_ptr<timeout_state<T>> state, cancellation_source source) {
    co_await sleep_for(duration);
    state->expire(source);
}

NEFORCE_END_INNER__
/// @endcond


/**
 * @brief 并发等待全部任务
 * @tparam Tasks 任务类型
 * @param tasks 要等待的任务
 * @return 结果元组任务
 *
 * 全部子任务在当前执行器上并发启动。
 * 子任务结果为 result 时错误保留在元组内，同时取消其余子任务。
 */
template <typename... Tasks>
auto when_all(Tasks... tasks)
        -> task<tuple<typename inner::when_all_value<typename Tasks::promise_type::value_type>::type...>> {
    using results_type = tuple<typename inner::when_all_value<typename Tasks::promise_type::value_type>::type...>;
    auto executor = co_await inner::current_executor{};
    if (!executor) {
        executor = any_executor(make_inline_executor());
    }

    cancellation_source group;
    inner::when_all_state state;
    state.source_ = &group;

    auto children = _NEFORCE make_tuple(_NEFORCE move(tasks)...);
    auto started = [&]<size_t... Is>(index_sequence<Is...>) {
        ((_NEFORCE get<Is>(children).set_cancellation_slot(group.signal().slot())), ...);
        return _NEFORCE make_tuple(_NEFORCE spawn(executor, _NEFORCE move(_NEFORCE get<Is>(children)))...);
    }(index_sequence_for<Tasks...>{});

    results_type results;
    co_await inner::when_all_seq<0, sizeof...(Tasks)>(started, state, results);
    if (state.exception_) {
        rethrow_exception(state.exception_);
    }
    co_return results;
}

/**
 * @brief 并发等待首个完成的任务
 * @tparam Tasks 任务类型
 * @param tasks 要等待的任务
 * @return 赢家下标
 *
 * 首个完成者胜出并取消其余子任务。
 * 输家的结果被丢弃，输家任务继续运行到自行结束。
 */
template <typename... Tasks>
task<size_t> when_any(Tasks... tasks) {
    static_assert(sizeof...(Tasks) > 0, "when_any requires at least one task");

    auto executor = co_await inner::current_executor{};
    if (!executor) {
        executor = any_executor(make_inline_executor());
    }

    auto state = make_shared<inner::when_any_state>();
    cancellation_source group;
    state->source_ = &group;

    auto children = _NEFORCE make_tuple(_NEFORCE move(tasks)...);
    [&]<size_t... Is>(index_sequence<Is...>) {
        ((_NEFORCE get<Is>(children).set_cancellation_slot(group.signal().slot())), ...);
        (_NEFORCE detach(_NEFORCE spawn(executor, inner::when_any_runner(_NEFORCE move(_NEFORCE get<Is>(children)),
                                                                         state, static_cast<int>(Is)))),
         ...);
    }(index_sequence_for<Tasks...>{});

    co_await state->event_;
    co_return static_cast<size_t>(state->winner_.load(memory_order_acquire));
}

/**
 * @brief 给任务加超时
 * @tparam T 结果类型
 * @param t 被等待的任务
 * @param duration 超时时长
 * @return 任务结果或 timed_out
 *
 * 超时后立即返回 timed_out 并请求取消任务。
 * 任务可能继续运行，资源随任务存活到完成。
 */
template <typename T>
task<result<T>> timeout(task<T> t, const milliseconds duration) {
    auto executor = co_await inner::current_executor{};
    if (!executor) {
        executor = any_executor(make_inline_executor());
    }

    auto state = make_shared<inner::timeout_state<T>>();
    cancellation_source source;
    const cancellation_source sleeper_source;
    auto runner = inner::timeout_task_runner(_NEFORCE move(t), state);
    runner.set_cancellation_slot(source.signal().slot());
    _NEFORCE detach(_NEFORCE spawn(executor, move(runner)));
    auto sleeper = inner::timeout_sleep_runner<T>(duration, state, source);
    sleeper.set_cancellation_slot(sleeper_source.signal().slot());
    _NEFORCE detach(_NEFORCE spawn(executor, _NEFORCE move(sleeper)));

    co_await state->event_;
    sleeper_source.cancel();
    if (state->exception_) {
        rethrow_exception(state->exception_);
    }
    if (state->timed_out_) {
        co_return unexpected(make_error_code(errc::timed_out));
    }
    co_return _NEFORCE move(*state->value_);
}

/** @} */ // Coroutine

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_COROUTINE_COMPOSE_HPP__
