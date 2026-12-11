#ifndef NEFORCE_CORE_ASYNC_COROUTINE_TASK_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_TASK_HPP__

/**
 * @file task.hpp
 * @brief 唯一异步任务类型
 *
 * 惰性、单次、可取消；支持 co_await、spawn、detach 与 sync_wait。
 */

#include "NeForce/core/async/coroutine/cancellation.hpp"
#include "NeForce/core/async/coroutine/coroutine.hpp"
#include "NeForce/core/async/coroutine/frame_alloc.hpp"
#include "NeForce/core/async/execution/any_executor.hpp"
#include "NeForce/core/exception/system_exception.hpp"
#include "NeForce/core/exception/exception_ptr.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/core/utility/expected.hpp"
#include "NeForce/core/utility/tuple.hpp"
#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup Coroutine 协程
 * @brief 协程支持
 * @{
 */

/**
 * @brief 通用结果类型
 * @tparam T 值类型
 */
template <typename T>
using result = expected<T, error_code>;

/**
 * @struct unit
 * @brief 无值结果的占位类型
 */
struct unit {};

/**
 * @enum async_error
 * @brief 异步框架错误码
 */
enum class async_error : int32_t {
    no_running_executor = 1, ///< 没有可用的执行器
    invalid_task = 2         ///< 任务无效
};

/**
 * @class async_error_category
 * @brief 异步错误类别
 */
class NEFORCE_API async_error_category final : public error_category {
public:
    NEFORCE_NODISCARD const char* name() const noexcept override { return "async"; }

    NEFORCE_NODISCARD string message(int32_t ev) const override;
};


/**
 * @brief 获取异步错误类别
 * @return 错误类别引用
 */
NEFORCE_API const error_category& async_category() noexcept;

/**
 * @brief 构造异步错误码
 * @param e 错误枚举
 * @return 错误码
 */
inline error_code make_error_code(const async_error e) noexcept {
    return error_code(static_cast<int32_t>(e), async_category());
}

template <typename T>
class task;


/// @cond
NEFORCE_BEGIN_INNER__
template <typename T>
struct is_task : false_type {};

template <typename T>
struct is_task<task<T>> : true_type {};

template <typename T>
struct is_result : false_type {};

template <typename T, typename E>
struct is_result<expected<T, E>> : true_type {};

template <typename T>
constexpr bool is_result_v = is_result<T>::value;
NEFORCE_END_INNER__
/// @endcond


/**
 * @brief 启动任务并返回热任务
 * @tparam T 结果类型
 * @param ex 执行器
 * @param t 任务
 * @return 已启动的任务
 */
template <typename T>
task<T> spawn(any_executor ex, task<T> t);

/**
 * @brief 放弃任务所有权
 * @tparam T 结果类型
 * @param t 任务
 *
 * 不取消；任务完成后帧自行销毁。
 */
template <typename T>
void detach(task<T> t);

/**
 * @brief 同步等待任务
 * @tparam T 结果类型
 * @param t 任务
 * @return 任务结果
 */
template <typename T>
T sync_wait(task<T> t);

/**
 * @brief 在指定执行器上同步等待任务
 * @tparam T 结果类型
 * @param t 任务
 * @param ex 执行器
 * @return 任务结果
 *
 * @note 未启动的任务会在 ex 上启动；已启动的任务直接等待
 */
template <typename T>
T sync_wait(task<T> t, any_executor ex);

/**
 * @brief 同步等待任务（可失败）
 * @tparam T 结果类型
 * @param t 任务
 * @return 任务结果或错误
 */
template <typename T>
result<T> try_sync_wait(task<T> t);

/**
 * @brief 同步等待任务（带超时）
 * @tparam T 结果类型
 * @param t 任务
 * @param timeout 超时
 * @return 任务结果或错误
 */
template <typename T>
result<T> try_sync_wait(task<T> t, milliseconds timeout);


/// @cond
NEFORCE_BEGIN_INNER__
struct task_state {
    atomic<bool> started_{false};
    atomic<bool> completed_{false};
    atomic<bool> has_waiter_{false};
    atomic<bool> detached_{false};
    bool finishing_{false};
    any_executor executor_;
    work_handle work_;
    mutex m_;
    condition_variable cv_;
    exception_ptr exception_;
    coroutine_handle<> continuation_;
    task_state* next_completion_{nullptr};
    coroutine_handle<> frame_{nullptr};
    bool destroy_on_completion_{false};
};

inline task_state*& completion_queue() noexcept {
    thread_local task_state* head = nullptr;
    return head;
}

struct completion_sink {
    struct promise_type : coroutine_frame_alloc {
        completion_sink get_return_object() {
            return completion_sink{coroutine_handle<promise_type>::from_promise(*this)};
        }

        suspend_always initial_suspend() noexcept { return {}; }

        suspend_always final_suspend() noexcept { return {}; }

        void return_void() noexcept {}

        void unhandled_exception() noexcept {}
    };

    coroutine_handle<promise_type> handle;
};

inline completion_sink run_completion_sink() {
    for (;;) {
        auto& head = completion_queue();
        while (head != nullptr) {
            task_state* const state = head;
            head = state->next_completion_;
            state->next_completion_ = nullptr;

            const coroutine_handle<> frame = state->frame_;
            const bool destroy = state->destroy_on_completion_;
            {
                // Publish after the finished frame is suspended; the owner may destroy it
                // as soon as the lock is released, so nothing below may touch it again.
                unique_lock<mutex> guard(state->m_);
                state->completed_.store(true, memory_order_seq_cst);
                if (state->has_waiter_.load(memory_order_seq_cst)) {
                    state->cv_.notify_all();
                }
            }
            if (destroy) {
                frame.destroy();
            }
        }
        co_await suspend_always{};
    }
}

inline coroutine_handle<> completion_sink_handle() noexcept {
    struct holder {
        coroutine_handle<> handle;

        ~holder() {
            if (handle) {
                handle.destroy();
            }
        }
    };

    thread_local holder sink = [] {
        auto object = run_completion_sink();
        return holder{object.handle};
    }();
    return sink.handle;
}

template <typename Promise>
struct task_final_awaiter {
    bool await_ready() noexcept { return false; }

    coroutine_handle<> await_suspend(coroutine_handle<Promise> handle) noexcept {
        auto& state = handle.promise().state_;
        state.work_.reset();
        coroutine_handle<> continuation{nullptr};
        bool deferred = false;
        {
            unique_lock<mutex> guard(state.m_);
            if (state.continuation_ != nullptr) {
                state.completed_.store(true, memory_order_seq_cst);
                if (state.has_waiter_.load(memory_order_seq_cst)) {
                    state.cv_.notify_all();
                }
                continuation = state.continuation_;
                state.continuation_ = nullptr;
            } else {
                state.finishing_ = true;
                state.frame_ = handle;
                state.destroy_on_completion_ = state.detached_.load(memory_order_seq_cst);
                state.next_completion_ = completion_queue();
                completion_queue() = &state;
                deferred = true;
            }
        }
        return deferred ? completion_sink_handle() : continuation;
    }

    void await_resume() noexcept {}
};
NEFORCE_END_INNER__
/// @endcond


/**
 * @class task
 * @brief 惰性、单次、可取消的异步任务
 * @tparam T 结果类型
 */
template <typename T>
class task {
public:
    /**
     * @struct promise_type
     * @brief 协程 promise
     */
    struct promise_type : coroutine_frame_alloc {
        using value_type = T; ///< 结果类型别名

        inner::task_state state_;   ///< 共享状态
        optional<T> result_;        ///< 结果值
        cancellation_state cancel_; ///< 取消状态

        task get_return_object() { return task{coroutine_handle<promise_type>::from_promise(*this)}; }

        suspend_always initial_suspend() noexcept { return {}; }

        auto final_suspend() noexcept { return inner::task_final_awaiter<promise_type>{}; }

        void return_value(T value) { result_.emplace(_NEFORCE move(value)); }

        void unhandled_exception() noexcept { state_.exception_ = current_exception(); }

        void set_cancellation_slot(const cancellation_slot& slot) { cancel_.bind(slot); }

        NEFORCE_NODISCARD bool is_cancelled() const noexcept { return cancel_.is_cancelled(); }

        NEFORCE_NODISCARD error_code cancellation_reason() const { return cancel_.reason(); }

        NEFORCE_NODISCARD cancellation_slot get_cancellation_slot() const noexcept { return cancel_.slot(); }

        NEFORCE_NODISCARD any_executor get_executor() const noexcept { return state_.executor_; }

        NEFORCE_NODISCARD cancellation_slot make_cancellation_slot() const { return cancel_.signal().slot(); }

        template <typename U>
        auto await_transform(task<U>& child) {
            child.bind_cancellation(cancel_.signal().slot());
            child.inherit_executor(state_.executor_);
            return child.operator co_await();
        }

        template <typename U>
        auto await_transform(task<U>&& child) {
            child.bind_cancellation(cancel_.signal().slot());
            child.inherit_executor(state_.executor_);
            return child.operator co_await();
        }

        template <typename Awaitable, enable_if_t<!inner::is_task<decay_t<Awaitable>>::value, int> = 0>
        decltype(auto) await_transform(Awaitable&& awaitable) {
            return _NEFORCE forward<Awaitable>(awaitable);
        }
    };

    /**
     * @struct awaiter
     * @brief co_await 等待器
     */
    struct awaiter {
        coroutine_handle<promise_type> handle_; ///< 协程句柄

        NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

        bool await_suspend(coroutine_handle<> continuation) noexcept {
            auto& state = handle_.promise().state_;
            unique_lock<mutex> guard(state.m_);
            if (state.completed_.load(memory_order_seq_cst)) {
                return false;
            }
            if (state.finishing_) {
                state.has_waiter_.store(true, memory_order_seq_cst);
                state.cv_.wait(guard, [&state] { return state.completed_.load(memory_order_seq_cst); });
                return false;
            }
            state.has_waiter_.store(true, memory_order_seq_cst);
            state.continuation_ = continuation;
            return true;
        }

        T await_resume() {
            auto handle = handle_;
            handle_ = nullptr;
            auto& promise = handle.promise();
            if (promise.state_.exception_) {
                const auto exception = promise.state_.exception_;
                handle.destroy();
                _NEFORCE rethrow_exception(exception);
            }
            T value = _NEFORCE move(*promise.result_);
            handle.destroy();
            return value;
        }
    };

    task() noexcept = default;

    task(task&& other) noexcept :
    handle_(other.handle_),
    finished_(other.finished_) {
        other.handle_ = nullptr;
        other.finished_ = false;
    }

    task& operator=(task&& other) noexcept {
        if (this != &other) {
            release(true);
            handle_ = other.handle_;
            finished_ = other.finished_;
            other.handle_ = nullptr;
            other.finished_ = false;
        }
        return *this;
    }

    ~task() { release(true); }

    task(const task&) = delete;
    task& operator=(const task&) = delete;

    /**
     * @brief 检查任务是否有效
     * @return 有效返回 true
     */
    NEFORCE_NODISCARD bool valid() const noexcept { return handle_ != nullptr; }

    /**
     * @brief 检查任务是否已启动
     * @return 已启动返回 true
     */
    NEFORCE_NODISCARD bool started() const noexcept {
        return handle_ && handle_.promise().state_.started_.load(memory_order_acquire);
    }

    /**
     * @brief 绑定任务的恢复执行器
     * @param ex 执行器
     * @return 任务自身
     * @note 仅对未启动的任务生效
     */
    task on(any_executor ex) && {
        if (handle_ && !handle_.promise().state_.started_.load(memory_order_acquire)) {
            handle_.promise().state_.executor_ = _NEFORCE move(ex);
        }
        return _NEFORCE move(*this);
    }

    /**
     * @brief 检查任务是否已完成
     * @return 已完成返回 true
     */
    NEFORCE_NODISCARD bool done() const noexcept {
        return finished_ || (handle_ && handle_.promise().state_.completed_.load(memory_order_acquire));
    }

    /**
     * @brief 获取任务绑定的执行器
     * @return 执行器；未绑定时为空
     */
    NEFORCE_NODISCARD any_executor get_executor() const noexcept {
        return handle_ ? handle_.promise().get_executor() : any_executor{};
    }

    /**
     * @brief 获取 co_await 等待器
     * @return 等待器
     * @note 等待会消费任务
     */
    awaiter operator co_await() & noexcept { return make_awaiter(); }

    /**
     * @brief 获取 co_await 等待器
     * @return 等待器
     * @note 等待会消费任务
     */
    awaiter operator co_await() && noexcept { return make_awaiter(); }

    /**
     * @brief 恢复任务执行
     */
    void resume() {
        if (handle_ && !done()) {
            handle_.resume();
        }
    }

    /**
     * @brief 同步获取结果
     * @return 任务结果
     */
    T get() {
        if (!handle_) {
            NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(async_error::invalid_task)));
        }
        if (stopped_wait_needed()) {
            return wait_result();
        }
        bool expected = false;
        static_cast<void>(
                handle_.promise().state_.started_.compare_exchange_strong(expected, true, memory_order_acq_rel));
        while (!done()) {
            handle_.resume();
        }
        return take_result();
    }

    /**
     * @brief 设置取消槽
     * @param slot 取消槽
     */
    void set_cancellation_slot(const cancellation_slot& slot) {
        if (handle_) {
            handle_.promise().set_cancellation_slot(slot);
        }
    }

    /**
     * @brief 检查任务是否被取消
     * @return 已取消返回 true
     */
    NEFORCE_NODISCARD bool is_cancelled() const noexcept { return handle_ && handle_.promise().is_cancelled(); }

    /**
     * @brief 获取任务的取消槽
     * @return 父任务传入的取消槽
     */
    NEFORCE_NODISCARD cancellation_slot get_cancellation_slot() const noexcept {
        return handle_ ? handle_.promise().get_cancellation_slot() : cancellation_slot{};
    }

    /**
     * @brief 获取任务的取消原因
     * @return 已取消时返回取消原因，否则返回空错误码
     */
    NEFORCE_NODISCARD error_code cancellation_reason() const {
        return handle_ ? handle_.promise().cancellation_reason() : error_code{};
    }

private:
    friend task<T> spawn<T>(any_executor ex, task<T> t);
    friend void detach<T>(task<T> t);
    friend T sync_wait<T>(task<T> t);
    friend T sync_wait<T>(task<T> t, any_executor ex);
    friend result<T> try_sync_wait<T>(task<T> t);
    friend result<T> try_sync_wait<T>(task<T> t, milliseconds timeout);

    template <typename>
    friend class task;

    explicit task(coroutine_handle<promise_type> handle) :
    handle_(handle) {}

    awaiter make_awaiter() noexcept {
        auto handle = handle_;
        handle_ = nullptr;
        if (handle) {
            auto& state = handle.promise().state_;
            bool expected = false;
            if (state.started_.compare_exchange_strong(expected, true, memory_order_acq_rel)) {
                handle.resume();
            }
        }
        return awaiter{handle};
    }

    void bind_cancellation(cancellation_slot slot) {
        if (handle_) {
            handle_.promise().set_cancellation_slot(slot);
        }
    }

    void inherit_executor(any_executor executor) {
        if (handle_ && !handle_.promise().state_.executor_) {
            handle_.promise().state_.executor_ = _NEFORCE move(executor);
        }
    }

    NEFORCE_NODISCARD bool stopped_wait_needed() const noexcept {
        const auto& state = handle_.promise().state_;
        return state.started_.load(memory_order_acquire) && !state.completed_.load(memory_order_acquire);
    }

    T take_result() {
        auto& promise = handle_.promise();
        if (promise.state_.exception_) {
            rethrow_exception(promise.state_.exception_);
        }
        T value = _NEFORCE move(*promise.result_);
        finished_ = true;
        return value;
    }

    T wait_result() {
        auto& state = handle_.promise().state_;
        {
            unique_lock<mutex> guard(state.m_);
            if (!state.completed_.load(memory_order_seq_cst)) {
                state.has_waiter_.store(true, memory_order_seq_cst);
                state.cv_.wait(guard, [&state] { return state.completed_.load(memory_order_seq_cst); });
            }
        }
        return take_result();
    }
    void release(const bool cancel_started = false) noexcept {
        if (!handle_) {
            return;
        }
        auto handle = handle_;
        handle_ = nullptr;
        auto& state = handle.promise().state_;
        if (!state.started_.load(memory_order_acquire)) {
            handle.destroy();
            return;
        }

        bool cancel_now = false;
        {
            unique_lock<mutex> guard(state.m_);
            if (!state.completed_.load(memory_order_seq_cst)) {
                if (state.finishing_) {
                    state.has_waiter_.store(true, memory_order_seq_cst);
                    state.cv_.wait(guard, [&state] { return state.completed_.load(memory_order_seq_cst); });
                } else {
                    state.detached_.store(true, memory_order_release);
                    cancel_now = cancel_started;
                }
            }
        }

        if (cancel_now) {
            handle.promise().cancel_.source().cancel(make_cancellation_error());
            return;
        }
        if (!state.completed_.load(memory_order_seq_cst)) {
            return;
        }
        handle.destroy();
    }

    coroutine_handle<promise_type> handle_{nullptr};
    bool finished_{false};
};

/**
 * @brief void 特化任务
 */
template <>
class task<void> {
public:
    struct promise_type : coroutine_frame_alloc {
        using value_type = void; ///< 结果类型别名

        inner::task_state state_;   ///< 共享状态
        cancellation_state cancel_; ///< 取消状态

        task get_return_object() { return task{coroutine_handle<promise_type>::from_promise(*this)}; }

        suspend_always initial_suspend() noexcept { return {}; }

        auto final_suspend() noexcept { return inner::task_final_awaiter<promise_type>{}; }

        void return_void() noexcept {}

        void unhandled_exception() noexcept { state_.exception_ = current_exception(); }

        void set_cancellation_slot(const cancellation_slot& slot) { cancel_.bind(slot); }

        NEFORCE_NODISCARD bool is_cancelled() const noexcept { return cancel_.is_cancelled(); }

        NEFORCE_NODISCARD error_code cancellation_reason() const { return cancel_.reason(); }

        NEFORCE_NODISCARD cancellation_slot get_cancellation_slot() const noexcept { return cancel_.slot(); }

        NEFORCE_NODISCARD any_executor get_executor() const noexcept { return state_.executor_; }

        NEFORCE_NODISCARD cancellation_slot make_cancellation_slot() const { return cancel_.signal().slot(); }

        template <typename U>
        auto await_transform(task<U>& child) {
            child.bind_cancellation(cancel_.signal().slot());
            child.inherit_executor(state_.executor_);
            return child.operator co_await();
        }

        template <typename U>
        auto await_transform(task<U>&& child) {
            child.bind_cancellation(cancel_.signal().slot());
            child.inherit_executor(state_.executor_);
            return child.operator co_await();
        }

        template <typename Awaitable, enable_if_t<!inner::is_task<decay_t<Awaitable>>::value, int> = 0>
        decltype(auto) await_transform(Awaitable&& awaitable) {
            return _NEFORCE forward<Awaitable>(awaitable);
        }
    };

    struct awaiter {
        coroutine_handle<promise_type> handle_;

        NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

        bool await_suspend(coroutine_handle<> continuation) noexcept {
            auto& state = handle_.promise().state_;
            unique_lock<mutex> guard(state.m_);
            if (state.completed_.load(memory_order_seq_cst)) {
                return false;
            }
            if (state.finishing_) {
                state.has_waiter_.store(true, memory_order_seq_cst);
                state.cv_.wait(guard, [&state] { return state.completed_.load(memory_order_seq_cst); });
                return false;
            }
            state.has_waiter_.store(true, memory_order_seq_cst);
            state.continuation_ = continuation;
            return true;
        }

        void await_resume() {
            auto handle = handle_;
            handle_ = nullptr;
            const auto& promise = handle.promise();
            if (promise.state_.exception_) {
                const auto exception = promise.state_.exception_;
                handle.destroy();
                rethrow_exception(exception);
            }
            handle.destroy();
        }
    };

    task() noexcept = default;

    task(task&& other) noexcept :
    handle_(other.handle_),
    finished_(other.finished_) {
        other.handle_ = nullptr;
        other.finished_ = false;
    }

    task& operator=(task&& other) noexcept {
        if (this != &other) {
            release(true);
            handle_ = other.handle_;
            finished_ = other.finished_;
            other.handle_ = nullptr;
            other.finished_ = false;
        }
        return *this;
    }

    ~task() { release(true); }

    task(const task&) = delete;
    task& operator=(const task&) = delete;

    NEFORCE_NODISCARD bool valid() const noexcept { return handle_ != nullptr; }

    NEFORCE_NODISCARD bool started() const noexcept {
        return handle_ && handle_.promise().state_.started_.load(memory_order_acquire);
    }

    /**
     * @brief 绑定任务的恢复执行器
     * @param ex 执行器
     * @return 任务自身
     * @note 仅对未启动的任务生效
     */
    task on(any_executor ex) && {
        if (handle_ && !handle_.promise().state_.started_.load(memory_order_acquire)) {
            handle_.promise().state_.executor_ = _NEFORCE move(ex);
        }
        return _NEFORCE move(*this);
    }

    NEFORCE_NODISCARD bool done() const noexcept {
        return finished_ || (handle_ && handle_.promise().state_.completed_.load(memory_order_acquire));
    }

    /**
     * @brief 获取任务绑定的执行器
     * @return 执行器，未绑定时为空
     */
    NEFORCE_NODISCARD any_executor get_executor() const noexcept {
        return handle_ ? handle_.promise().get_executor() : any_executor{};
    }

    /**
     * @brief 获取 co_await 等待器
     * @return 等待器
     * @note 等待会消费任务
     */
    awaiter operator co_await() & noexcept { return make_awaiter(); }

    /**
     * @brief 获取 co_await 等待器
     * @return 等待器
     * @note 等待会消费任务
     */
    awaiter operator co_await() && noexcept { return make_awaiter(); }

    void resume() {
        if (handle_ && !done()) {
            handle_.resume();
        }
    }

    void get() {
        if (!handle_) {
            throw system_exception(make_error_code(async_error::invalid_task));
        }
        if (stopped_wait_needed()) {
            wait_result();
            return;
        }
        bool expected = false;
        static_cast<void>(
                handle_.promise().state_.started_.compare_exchange_strong(expected, true, memory_order_acq_rel));
        while (!done()) {
            handle_.resume();
        }
        take_result();
    }

    void set_cancellation_slot(const cancellation_slot& slot) {
        if (handle_) {
            handle_.promise().set_cancellation_slot(slot);
        }
    }

    NEFORCE_NODISCARD bool is_cancelled() const noexcept { return handle_ && handle_.promise().is_cancelled(); }

    /**
     * @brief 获取任务的取消槽
     * @return 父任务传入的取消槽
     */
    NEFORCE_NODISCARD cancellation_slot get_cancellation_slot() const noexcept {
        return handle_ ? handle_.promise().get_cancellation_slot() : cancellation_slot{};
    }

    /**
     * @brief 获取任务的取消原因
     * @return 已取消时返回取消原因，否则返回空错误码
     */
    NEFORCE_NODISCARD error_code cancellation_reason() const {
        return handle_ ? handle_.promise().cancellation_reason() : error_code{};
    }

private:
    friend task<void> spawn<void>(any_executor ex, task<void> t);
    friend void detach<void>(task<void> t);
    friend void sync_wait<void>(task<void> t);
    friend void sync_wait<void>(task<void> t, any_executor ex);
    friend result<void> try_sync_wait<void>(task<void> t);
    friend result<void> try_sync_wait<void>(task<void> t, milliseconds timeout);

    template <typename>
    friend class task;

    explicit task(coroutine_handle<promise_type> handle) :
    handle_(handle) {}

    awaiter make_awaiter() noexcept {
        auto handle = handle_;
        handle_ = nullptr;
        if (handle) {
            auto& state = handle.promise().state_;
            bool expected = false;
            if (state.started_.compare_exchange_strong(expected, true, memory_order_acq_rel)) {
                handle.resume();
            }
        }
        return awaiter{handle};
    }

    void bind_cancellation(cancellation_slot slot) {
        if (handle_) {
            handle_.promise().set_cancellation_slot(slot);
        }
    }

    void inherit_executor(any_executor executor) {
        if (handle_ && !handle_.promise().state_.executor_) {
            handle_.promise().state_.executor_ = _NEFORCE move(executor);
        }
    }

    NEFORCE_NODISCARD bool stopped_wait_needed() const noexcept {
        const auto& state = handle_.promise().state_;
        return state.started_.load(memory_order_acquire) && !state.completed_.load(memory_order_acquire);
    }

    void take_result() {
        const auto& promise = handle_.promise();
        if (promise.state_.exception_) {
            rethrow_exception(promise.state_.exception_);
        }
        finished_ = true;
    }

    void wait_result() {
        auto& state = handle_.promise().state_;
        {
            unique_lock<mutex> guard(state.m_);
            if (!state.completed_.load(memory_order_seq_cst)) {
                state.has_waiter_.store(true, memory_order_seq_cst);
                state.cv_.wait(guard, [&state] { return state.completed_.load(memory_order_seq_cst); });
            }
        }
        take_result();
    }

    void release(const bool cancel_started = false) noexcept {
        if (!handle_) {
            return;
        }
        auto handle = handle_;
        handle_ = nullptr;
        auto& state = handle.promise().state_;
        if (!state.started_.load(memory_order_acquire)) {
            handle.destroy();
            return;
        }

        bool cancel_now = false;
        {
            unique_lock<mutex> guard(state.m_);
            if (!state.completed_.load(memory_order_seq_cst)) {
                if (state.finishing_) {
                    state.has_waiter_.store(true, memory_order_seq_cst);
                    state.cv_.wait(guard, [&state] { return state.completed_.load(memory_order_seq_cst); });
                } else {
                    state.detached_.store(true, memory_order_release);
                    cancel_now = cancel_started;
                }
            }
        }

        if (cancel_now) {
            handle.promise().cancel_.source().cancel(make_cancellation_error());
            return;
        }
        if (!state.completed_.load(memory_order_seq_cst)) {
            return;
        }
        handle.destroy();
    }

    coroutine_handle<promise_type> handle_{nullptr};
    bool finished_{false};
};


template <typename T>
task<T> spawn(any_executor ex, task<T> t) {
    if (!t.valid()) {
        return t;
    }
    auto& state = t.handle_.promise().state_;
    state.executor_ = move(ex);
    state.work_ = state.executor_.acquire_work();
    bool expected = false;
    if (!state.started_.compare_exchange_strong(expected, true, memory_order_acq_rel)) {
        return t;
    }
    t.handle_.resume();
    return t;
}

template <typename T>
void detach(task<T> t) {
    t.release(false);
}

template <typename T>
T sync_wait(task<T> t) {
    if (!t.valid()) {
        throw system_exception(make_error_code(async_error::invalid_task));
    }
    if (!t.started()) {
        auto executor = t.handle_.promise().state_.executor_;
        if (!executor) {
            executor = any_executor(make_inline_executor());
        }
        t = spawn(_NEFORCE move(executor), _NEFORCE move(t));
    } else {
        auto* context = t.handle_.promise().state_.executor_.context();
        if (context != nullptr && t.handle_.promise().state_.executor_.running_in_this_thread()) {
            throw system_exception(make_error_code(async_error::no_running_executor));
        }
    }
    return t.wait_result();
}

template <typename T>
T sync_wait(task<T> t, any_executor ex) {
    if (!t.valid()) {
        throw system_exception(make_error_code(async_error::invalid_task));
    }
    if (!t.started()) {
        const auto inline_ex = any_executor(make_inline_executor());
        if (!(ex == inline_ex) && ex && ex.running_in_this_thread()) {
            throw system_exception(make_error_code(async_error::no_running_executor));
        }
        if (!ex) {
            ex = inline_ex;
        }
        t = spawn(_NEFORCE move(ex), _NEFORCE move(t));
    } else {
        auto* context = t.handle_.promise().state_.executor_.context();
        if (context != nullptr && t.handle_.promise().state_.executor_.running_in_this_thread()) {
            throw system_exception(make_error_code(async_error::no_running_executor));
        }
    }
    return t.wait_result();
}

template <typename T>
result<T> try_sync_wait(task<T> t) {
    try {
        if constexpr (is_void_v<T>) {
            sync_wait(move(t));
            return result<void>{};
        } else {
            return sync_wait(move(t));
        }
    } catch (const system_exception& e) {
        return unexpected(e.code());
    }
}

template <typename T>
result<T> try_sync_wait(task<T> t, milliseconds timeout) {
    if (!t.valid()) {
        return unexpected(make_error_code(async_error::invalid_task));
    }
    if (!t.started()) {
        t = spawn(any_executor(make_inline_executor()), move(t));
    } else {
        auto* context = t.handle_.promise().state_.executor_.context();
        if (context != nullptr && t.handle_.promise().state_.executor_.running_in_this_thread()) {
            return unexpected(make_error_code(async_error::no_running_executor));
        }
    }
    auto& state = t.handle_.promise().state_;
    {
        unique_lock<mutex> guard(state.m_);
        if (!state.completed_.load(memory_order_seq_cst)) {
            state.has_waiter_.store(true, memory_order_seq_cst);
            state.cv_.wait_for(guard, timeout, [&state] { return state.completed_.load(memory_order_seq_cst); });
            if (!state.completed_.load(memory_order_seq_cst)) {
                if (state.finishing_) {
                    state.cv_.wait(guard, [&state] { return state.completed_.load(memory_order_seq_cst); });
                } else {
                    state.detached_.store(true, memory_order_release);
                    guard.unlock_quiet();
                    const auto handle = t.handle_;
                    t.handle_ = nullptr;
                    if (handle) {
                        handle.promise().cancel_.source().cancel(make_cancellation_error());
                    }
                    return unexpected(errc::timed_out);
                }
            }
        }
    }
    if constexpr (is_void_v<T>) {
        t.take_result();
        return result<void>{};
    } else {
        return t.take_result();
    }
}


/**
 * @brief 包装可调用对象为任务
 * @tparam F 可调用类型
 * @param f 可调用对象
 * @return 任务
 */
template <typename F>
auto make_task(F f);


template <typename F>
task<void> make_void_task(F f) {
    f();
    co_return;
}

template <typename F>
task<decay_t<decltype(declval<F>())>> make_value_task(F f) {
    co_return f();
}

template <typename F>
auto make_owned_task(F f) -> task<typename decay_t<invoke_result_t<F>>::promise_type::value_type> {
    using R = decay_t<invoke_result_t<F>>;
    using V = typename R::promise_type::value_type;
    if constexpr (is_void_v<V>) {
        co_await f();
        co_return;
    } else {
        co_return co_await f();
    }
}

template <typename F>
auto make_task(F f) {
    using R = decay_t<invoke_result_t<F>>;
    if constexpr (inner::is_task<R>::value) {
        return make_owned_task(move(f));
    } else if constexpr (is_void_v<R>) {
        return make_void_task(move(f));
    } else {
        return make_value_task(move(f));
    }
}


/**
 * @brief 带重试的异步操作
 * @tparam T 结果类型
 * @tparam Factory 工厂函数类型
 * @param factory 返回 Task 的工厂
 * @param max_attempts 最大尝试次数
 * @param should_retry 重试判定
 * @return 任务
 */
template <typename T, typename Factory>
task<T> retry(Factory factory, const size_t max_attempts, function<bool(const exception_ptr&)> should_retry = {}) {
    static_assert(is_invocable_r_v<task<T>, Factory>, "Factory must return task<T>");

    exception_ptr last_exception;

    for (size_t attempt = 0; attempt < max_attempts; ++attempt) {
        try {
            co_return co_await factory();
        } catch (...) {
            last_exception = current_exception();

            if (should_retry && !should_retry(last_exception)) {
                rethrow_exception(last_exception);
            }
            if (attempt == max_attempts - 1) {
                rethrow_exception(last_exception);
            }
        }
    }

    rethrow_exception(last_exception);
}


/**
 * @def NEFORCE_CO_TRY
 * @brief 失败即从协程返回错误
 */
#    define NEFORCE_CO_TRY(var, expr)                                                  \
        auto NEFORCE_CONCAT(_nf_res_, __LINE__) = (expr);                              \
        if (!NEFORCE_CONCAT(_nf_res_, __LINE__)) {                                     \
            co_return _NEFORCE unexpected(NEFORCE_CONCAT(_nf_res_, __LINE__).error()); \
        }                                                                              \
        var = _NEFORCE move(*NEFORCE_CONCAT(_nf_res_, __LINE__))

/**
 * @def NEFORCE_CO_TRYV
 * @brief result<void> 失败即返回
 */
#    define NEFORCE_CO_TRYV(expr)                                \
        do {                                                     \
            auto _nf_res_ = (expr);                              \
            if (!_nf_res_)                                       \
                co_return _NEFORCE unexpected(_nf_res_.error()); \
        } while (false)

/**
 * @def NEFORCE_CO_TRY_RECORD
 * @brief 失败记录错误并继续
 */
#    define NEFORCE_CO_TRY_RECORD(err, var, expr)                     \
        auto NEFORCE_CONCAT(_nf_res_, __LINE__) = (expr);             \
        if (!NEFORCE_CONCAT(_nf_res_, __LINE__)) {                    \
            err = NEFORCE_CONCAT(_nf_res_, __LINE__).error();         \
        } else {                                                      \
            var = _NEFORCE move(*NEFORCE_CONCAT(_nf_res_, __LINE__)); \
        }

/**
 * @def NEFORCE_CO_TRYV_RECORD
 * @brief result<void> 失败记录错误并继续
 */
#    define NEFORCE_CO_TRYV_RECORD(err, expr) \
        do {                                  \
            auto _nf_res_ = (expr);           \
            if (!_nf_res_)                    \
                err = _nf_res_.error();       \
        } while (false)

/** @} */ // Coroutine

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__

#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_COROUTINE_TASK_HPP__
