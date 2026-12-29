#ifndef NEFORCE_CORE_ASYNC_INTERNAL_CALLBACK_AWAITER_HPP__
#define NEFORCE_CORE_ASYNC_INTERNAL_CALLBACK_AWAITER_HPP__

/**
 * @file callback_awaiter.hpp
 * @brief 回调完成到协程等待适配器
 *
 * 把既有的 `void(error_code, T)` / `void(error_code)` 完成回调桥接为可 `co_await` 的等待器，
 * 使异步实现可以迁移到协程接口而不必一次性重写整个状态机。
 */

#include "NeForce/core/async/coroutine/task.hpp"
#include "NeForce/core/async/execution/any_executor.hpp"
#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/utility/optional.hpp"
#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

enum class completion_phase : int {
    pending = 0,
    suspended = 1,
    completed = 2,
    abandoned = 3
};


template <typename T>
struct completion_state {
    atomic<int> phase{static_cast<int>(completion_phase::pending)};
    coroutine_handle<> handle;
    error_code error;
    optional<T> value{};

    void complete(error_code ec, T result) {
        int expected = static_cast<int>(completion_phase::pending);
        if (phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::completed))) {
            error = ec;
            value = _NEFORCE move(result);
            return;
        }
        expected = static_cast<int>(completion_phase::suspended);
        if (phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::completed))) {
            error = ec;
            value = _NEFORCE move(result);
            if (handle) {
                handle.resume();
            }
        }
    }

    void abandon() {
        int expected = static_cast<int>(completion_phase::pending);
        if (phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::abandoned))) {
            return;
        }
        expected = static_cast<int>(completion_phase::suspended);
        phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::abandoned));
    }

    NEFORCE_NODISCARD bool ready() const noexcept {
        return phase.load(memory_order_acquire) == static_cast<int>(completion_phase::completed);
    }
};

template <>
struct completion_state<void> {
    atomic<int> phase{static_cast<int>(completion_phase::pending)};
    coroutine_handle<> handle;
    error_code error;

    void complete(error_code ec) {
        int expected = static_cast<int>(completion_phase::pending);
        if (phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::completed))) {
            error = ec;
            return;
        }
        expected = static_cast<int>(completion_phase::suspended);
        if (phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::completed))) {
            error = ec;
            if (handle) {
                handle.resume();
            }
        }
    }

    void abandon() {
        int expected = static_cast<int>(completion_phase::pending);
        if (phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::abandoned))) {
            return;
        }
        expected = static_cast<int>(completion_phase::suspended);
        phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::abandoned));
    }

    NEFORCE_NODISCARD bool ready() const noexcept {
        return phase.load(memory_order_acquire) == static_cast<int>(completion_phase::completed);
    }
};


template <typename T>
class callback_awaiter {
public:
    using callback_type = function<void(error_code, T)>;

private:
    shared_ptr<completion_state<T>> state_;

    void abandon() {
        if (state_) {
            state_->abandon();
        }
    }

public:
    callback_awaiter() :
    state_(make_shared<completion_state<T>>()) {}

    callback_awaiter(const callback_awaiter&) = delete;
    callback_awaiter& operator=(const callback_awaiter&) = delete;

    ~callback_awaiter() { abandon(); }

    callback_type handler() {
        auto state = state_;
        return [state](error_code ec, T value) { state->complete(ec, _NEFORCE move(value)); };
    }

    NEFORCE_NODISCARD bool await_ready() const noexcept { return state_->ready(); }

    bool await_suspend(coroutine_handle<> handle) noexcept {
        state_->handle = handle;
        int expected = static_cast<int>(completion_phase::pending);
        return static_cast<bool>(
                state_->phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::suspended)));
    }

    result<T> await_resume() {
        if (state_->error) {
            return unexpected(state_->error);
        }
        if (!state_->value) {
            return unexpected(make_error_code(errc::invalid_argument));
        }
        return _NEFORCE move(*state_->value);
    }
};

template <>
class callback_awaiter<void> {
public:
    using callback_type = function<void(error_code)>;

private:
    shared_ptr<completion_state<void>> state_;

    void abandon() {
        if (state_) {
            state_->abandon();
        }
    }

public:
    callback_awaiter() :
    state_(make_shared<completion_state<void>>()) {}

    callback_awaiter(const callback_awaiter&) = delete;
    callback_awaiter& operator=(const callback_awaiter&) = delete;

    ~callback_awaiter() { abandon(); }

    callback_type handler() {
        auto state = state_;
        return [state](error_code ec) { state->complete(ec); };
    }

    NEFORCE_NODISCARD bool await_ready() const noexcept { return state_->ready(); }

    bool await_suspend(coroutine_handle<> handle) noexcept {
        state_->handle = handle;
        int expected = static_cast<int>(completion_phase::pending);
        return state_->phase.compare_exchange_strong(expected, static_cast<int>(completion_phase::suspended));
    }

    result<void> await_resume() {
        if (state_->error) {
            return unexpected(state_->error);
        }
        return {};
    }
};


struct current_cancellation_slot {
    cancellation_slot slot_;

    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> handle) {
        slot_ = handle.promise().make_cancellation_slot();
        return false;
    }

    NEFORCE_NODISCARD cancellation_slot await_resume() { return _NEFORCE move(slot_); }
};

template <typename T, typename Starter>
task<result<T>> callback_operation(cancellation_slot slot, Starter starter) {
    reactor* ctx = co_await current_reactor{};
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (!slot.has_slot()) {
        slot = co_await current_cancellation_slot{};
    }

    callback_awaiter<T> wait;
    starter(*ctx, slot, wait.handler());
    co_return co_await wait;
}

template <typename T, typename Handler>
task<void> callback_runner(task<result<T>> operation, Handler handler) {
    result<T> outcome = unexpected(make_error_code(errc::operation_not_permitted));
    try {
        outcome = co_await _NEFORCE move(operation);
    } catch (const system_exception& e) {
        outcome = unexpected(e.code());
    } catch (const exception&) {
        outcome = unexpected(make_error_code(errc::io_error));
    } catch (...) {
        outcome = unexpected(make_error_code(errc::io_error));
    }
    handler(_NEFORCE move(outcome));
    co_return;
}

template <typename T, typename Handler>
void spawn_callback(any_executor executor, task<result<T>> operation, Handler handler) {
    _NEFORCE detach(_NEFORCE spawn(_NEFORCE move(executor),
                                   callback_runner<T, Handler>(_NEFORCE move(operation), _NEFORCE move(handler))));
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif
#endif // NEFORCE_CORE_ASYNC_INTERNAL_CALLBACK_AWAITER_HPP__
