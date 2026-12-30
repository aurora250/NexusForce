#ifndef NEFORCE_CORE_ASYNC_EXECUTION_REACTOR_WAIT_SRC__
#define NEFORCE_CORE_ASYNC_EXECUTION_REACTOR_WAIT_SRC__
#include <NeForce/core/async/coroutine/cancellation.hpp>
#include <NeForce/core/async/coroutine/coroutine.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @struct reactor_wait_state
 * @brief 一次 reactor 就绪等待的共享状态
 */
struct reactor_wait_state {
    enum : int {
        phase_pending = 0,   ///< 尚未挂起
        phase_suspended = 1, ///< 已挂起
        phase_completed = 2, ///< 已完成
        phase_abandoned = 3  ///< 等待方已放弃
    };

    reactor* ctx{nullptr};            ///< 关联事件循环
    native_socket_type handle{0};     ///< 目标句柄
    coroutine_handle<> continuation;  ///< 等待方协程
    atomic<int> phase{phase_pending}; ///< 当前阶段
    error_code error;                 ///< 等待结果错误码
    uint32_t events{0};               ///< 就绪事件

    /**
     * @brief 完成等待
     * @param ec 错误码
     * @param ev 就绪事件
     */
    void complete(const error_code ec, const uint32_t ev) noexcept {
        int expected = phase_pending;
        if (phase.compare_exchange_strong(expected, phase_completed, memory_order_acq_rel)) {
            error = ec;
            events = ev;
            return;
        }
        expected = phase_suspended;
        if (phase.compare_exchange_strong(expected, phase_completed, memory_order_acq_rel)) {
            error = ec;
            events = ev;
            if (continuation) {
                continuation.resume();
            }
        }
    }

    /**
     * @brief 标记等待方已放弃
     */
    void abandon() noexcept {
        int expected = phase_pending;
        if (phase.compare_exchange_strong(expected, phase_abandoned, memory_order_acq_rel)) {
            return;
        }
        expected = phase_suspended;
        phase.compare_exchange_strong(expected, phase_abandoned, memory_order_acq_rel);
    }
};

/**
 * @struct reactor_wait_awaiter
 * @brief reactor 就绪等待的等待器
 */
struct reactor_wait_awaiter {
    reactor* ctx{nullptr};                 ///< 关联事件循环
    native_socket_type handle{0};          ///< 目标句柄
    io_event interest{io_event::readable}; ///< 关注事件
    cancellation_slot slot;                ///< 取消槽
    shared_ptr<reactor_wait_state> state;  ///< 等待状态

    /**
     * @brief 是否需要挂起
     * @return 总是返回 false
     */
    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    /**
     * @brief 析构等待器
     */
    ~reactor_wait_awaiter() {
        if (state) {
            state->abandon();
        }
    }

    /**
     * @brief 注册就绪回调并挂起
     * @tparam Promise 等待方 promise 类型
     * @param continuation 等待方协程
     * @return 完成时是否立即继续执行
     */
    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> continuation) {
        state = make_shared<reactor_wait_state>();
        state->ctx = ctx;
        state->handle = handle;
        state->continuation = continuation;

        const auto events = interest == io_event::readable ? epoll_event::in : epoll_event::out;
        try {
            ctx->add_fd(handle, events, [state = state](int, epoll_event ready, error_code ec) {
                state->complete(ec, static_cast<uint32_t>(ready));
            });
        } catch (const system_exception& e) {
            state->phase.store(reactor_wait_state::phase_completed, memory_order_release);
            state->error = e.code();
            return false;
        }

        if (!slot.has_slot()) {
            slot = continuation.promise().make_cancellation_slot();
        }
        if (slot.has_slot()) {
            if (slot.is_cancelled()) {
                ctx->remove_fd(handle);
                state->phase.store(reactor_wait_state::phase_completed, memory_order_release);
                state->error = make_operation_aborted();
                return false;
            }
            slot.assign([state = state] {
                state->ctx->remove_fd(state->handle);
                state->complete(make_operation_aborted(), 0);
            });
        }

        int expected = reactor_wait_state::phase_pending;
        return state->phase.compare_exchange_strong(expected, reactor_wait_state::phase_suspended,
                                                    memory_order_acq_rel);
    }

    /**
     * @brief 获取等待结果
     * @return 就绪事件或错误
     */
    result<io_event> await_resume() {
        try {
            ctx->remove_fd(handle);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
            // ignore
        }
        static_cast<void>(state->phase.load(memory_order_acquire));
        if (state->error) {
            return unexpected(state->error);
        }
        return (state->events & static_cast<uint32_t>(epoll_event::in)) != 0 ? io_event::readable : io_event::writable;
    }
};

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif
#endif // NEFORCE_CORE_ASYNC_EXECUTION_REACTOR_WAIT_SRC__
