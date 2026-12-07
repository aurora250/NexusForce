#ifndef NEFORCE_CORE_ASYNC_COROUTINE_FIBER_TASK_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_FIBER_TASK_HPP__

/**
 * @file task.hpp
 * @brief 有栈协程任务门面
 *
 * task<T> 持有帧句柄，负责任务的启动、等待、结果提取与销毁。
 */

#include "NeForce/core/async/coroutine/fiber/await.hpp"
#include "NeForce/core/async/coroutine/fiber/frame.hpp"
#include "NeForce/core/async/execution/any_executor.hpp"
#include "NeForce/core/async/execution/executor.hpp"
#include "NeForce/core/exception/errc.hpp"
#include "NeForce/core/exception/error_category.hpp"
#include "NeForce/core/exception/system_exception.hpp"
#include "NeForce/core/typeinfo/type_traits.hpp"
#include "NeForce/core/utility/expected.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

/**
 * @addtogroup Coroutine 协程
 * @{
 */

/**
 * @brief 协程结果类型
 * @tparam T 值类型
 */
template <typename T>
using result = expected<T, error_code>;

template <typename T>
class task;


NEFORCE_BEGIN_INNER__

template <typename T>
T take_handle(handle h) {
    if (!h || !h.done()) {
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::invalid_argument)));
    }
    const frame_state& state = h.context();
    const auto status = static_cast<frame_status>(state.status.load());
    if (status == frame_status::cancelled) {
        h.destroy();
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::operation_canceled)));
    }
    if (state.exception) {
        exception_ptr exception = state.exception;
        h.destroy();
        rethrow_exception(exception);
    }
    T value{};
    h.frame_ptr()->ops->take(h.frame_ptr(), &value);
    h.destroy();
    return value;
}

inline void take_handle_void(handle h) {
    if (!h || !h.done()) {
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::invalid_argument)));
    }
    const frame_state& state = h.context();
    const auto status = static_cast<frame_status>(state.status.load());
    if (status == frame_status::cancelled) {
        h.destroy();
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::operation_canceled)));
    }
    if (state.exception) {
        exception_ptr exception = state.exception;
        h.destroy();
        rethrow_exception(exception);
    }
    h.frame_ptr()->ops->take(h.frame_ptr(), nullptr);
    h.destroy();
}

NEFORCE_END_INNER__


/**
 * @class task
 * @brief 有栈协程任务
 * @tparam T 结果类型
 */
template <typename T>
class task {
public:
    using value_type = T; ///< 结果类型

    task() noexcept = default;

    ~task() { reset(); }

    /**
     * @brief 移动构造
     * @param other 源任务
     */
    task(task&& other) noexcept :
    handle_(other.release()) {}

    /**
     * @brief 移动赋值
     * @param other 源任务
     * @return 自身引用
     */
    task& operator=(task&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = other.release();
        }
        return *this;
    }

    task(const task&) = delete;
    task& operator=(const task&) = delete;

    /**
     * @brief 检查任务是否有效
     * @return 有效返回 true
     */
    NEFORCE_NODISCARD bool valid() const noexcept { return static_cast<bool>(handle_); }

    /**
     * @brief 检查任务是否已启动
     * @return 已启动返回 true
     */
    NEFORCE_NODISCARD bool started() const noexcept {
        return valid() && (handle_.frame_ptr()->flags & frame_started) != 0U;
    }

    /**
     * @brief 检查任务是否完成
     * @return 完成返回 true
     */
    NEFORCE_NODISCARD bool done() const noexcept { return handle_.done(); }

    /**
     * @brief 获取任务执行器
     * @return 执行器
     */
    NEFORCE_NODISCARD any_executor get_executor() const noexcept {
        return valid() ? handle_.context().executor : any_executor{};
    }

    /**
     * @brief 绑定执行器
     * @param ex 执行器
     * @return 任务自身
     */
    task on(any_executor ex) && {
        if (valid() && !started()) {
            handle_.context().executor = move(ex);
        }
        return _NEFORCE move(*this);
    }

    /**
     * @brief 设置取消槽
     * @param slot 取消槽
     */
    void set_cancellation_slot(const cancellation_slot& slot) {
        if (valid()) {
            handle_.context().cancel.bind(slot);
        }
    }

    /**
     * @brief 检查是否已取消
     * @return 已取消返回 true
     */
    NEFORCE_NODISCARD bool is_cancelled() const noexcept { return valid() && handle_.context().cancel.is_cancelled(); }

    /**
     * @brief 获取取消原因
     * @return 取消原因
     */
    NEFORCE_NODISCARD error_code cancellation_reason() const {
        return valid() ? handle_.context().cancel.reason() : error_code{};
    }

    /**
     * @brief 请求取消
     */
    void request_cancel() {
        if (valid()) {
            handle_.request_cancel();
            handle_.context().cancel.source().cancel(make_cancellation_error());
        }
    }

    /**
     * @brief 是否已就绪
     * @return 已就绪返回 true
     */
    NEFORCE_NODISCARD bool await_ready() const noexcept { return done(); }

    /**
     * @brief 登记续体并启动子任务
     * @param parent 父帧
     * @return 需要挂起返回 true
     */
    bool await_suspend(handle parent) {
        frame* self = handle_.frame_ptr();
        if (self == nullptr) {
            return false;
        }
        self->state.cancel.bind(parent.context().cancel.signal().slot());
        if (!self->state.executor) {
            self->state.executor = parent.context().executor;
        }
        self->state.continuation = parent;
        self->flags |= frame_started;
        inner::enqueue_ready(self);
        return true;
    }

    /**
     * @brief 取任务结果
     * @return 结果
     */
    T await_resume() { return inner::take_handle<T>(release()); }

    /**
     * @brief 获取等待器
     * @return 任务自身
     * @note 等待会消费任务
     */
    task<T> get_awaiter() && noexcept { return _NEFORCE move(*this); }

    /**
     * @brief 取出结果
     * @return 结果
     * @throws system_exception 任务无效、被取消或失败
     */
    T take() { return inner::take_handle<T>(release()); }

    /**
     * @brief 获取帧句柄
     * @return 帧句柄
     */
    NEFORCE_NODISCARD handle frame_handle() const noexcept { return handle_; }

    /**
     * @brief 释放所有权
     * @return 帧句柄
     */
    handle release() noexcept {
        handle h = handle_;
        handle_ = handle{};
        return h;
    }

    /**
     * @brief 从帧句柄构造任务
     * @param h 帧句柄
     * @return 任务
     */
    static task from_handle(handle h) noexcept { return task(h); }

private:
    explicit task(handle h) noexcept :
    handle_(h) {}

    void reset() noexcept {
        if (!handle_) {
            return;
        }
        if (!started()) {
            handle_.destroy();
        } else if (handle_.done()) {
            handle_.destroy();
        } else {
            handle_.frame_ptr()->flags |= frame_detached;
            handle_.request_cancel();
        }
        handle_ = handle{};
    }

    handle handle_; ///< 帧句柄
};

/**
 * @class task
 * @brief void 任务特化
 */
template <>
class task<void> {
public:
    using value_type = void; ///< 结果类型

    task() noexcept = default;

    task(task&& other) noexcept :
    handle_(other.release()) {}

    task& operator=(task&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = other.release();
        }
        return *this;
    }

    ~task() { reset(); }

    task(const task&) = delete;
    task& operator=(const task&) = delete;

    NEFORCE_NODISCARD bool valid() const noexcept { return static_cast<bool>(handle_); }

    NEFORCE_NODISCARD bool started() const noexcept {
        return valid() && (handle_.frame_ptr()->flags & frame_started) != 0U;
    }

    NEFORCE_NODISCARD bool done() const noexcept { return handle_.done(); }

    NEFORCE_NODISCARD any_executor get_executor() const noexcept {
        return valid() ? handle_.context().executor : any_executor{};
    }

    task on(any_executor ex) && {
        if (valid() && !started()) {
            handle_.context().executor = move(ex);
        }
        return move(*this);
    }

    void set_cancellation_slot(const cancellation_slot& slot) {
        if (valid()) {
            handle_.context().cancel.bind(slot);
        }
    }

    NEFORCE_NODISCARD bool is_cancelled() const noexcept { return valid() && handle_.context().cancel.is_cancelled(); }

    NEFORCE_NODISCARD error_code cancellation_reason() const {
        return valid() ? handle_.context().cancel.reason() : error_code{};
    }

    void request_cancel() {
        if (valid()) {
            handle_.request_cancel();
            handle_.context().cancel.source().cancel(make_cancellation_error());
        }
    }

    NEFORCE_NODISCARD bool await_ready() const noexcept { return done(); }

    bool await_suspend(handle parent) {
        frame* self = handle_.frame_ptr();
        if (self == nullptr) {
            return false;
        }
        self->state.cancel.bind(parent.context().cancel.signal().slot());
        if (!self->state.executor) {
            self->state.executor = parent.context().executor;
        }
        self->state.continuation = parent;
        self->flags |= frame_started;
        inner::enqueue_ready(self);
        return true;
    }

    void await_resume() { inner::take_handle_void(release()); }

    task<void> get_awaiter() && noexcept { return move(*this); }

    void take() { inner::take_handle_void(release()); }

    NEFORCE_NODISCARD handle frame_handle() const noexcept { return handle_; }

    handle release() noexcept {
        const handle h = handle_;
        handle_ = handle{};
        return h;
    }

    static task from_handle(handle h) noexcept { return task(h); }

private:
    explicit task(handle h) noexcept :
    handle_(h) {}

    void reset() noexcept {
        if (!handle_) {
            return;
        }
        if (!started() || handle_.done()) {
            handle_.destroy();
        } else {
            handle_.frame_ptr()->flags |= frame_detached;
            handle_.request_cancel();
        }
        handle_ = handle{};
    }

    handle handle_;
};


/**
 * @brief 启动任务
 * @tparam T 结果类型
 * @param ex 执行器
 * @param t 任务
 * @return 任务
 */
template <typename T>
task<T> spawn(any_executor ex, task<T> t) {
    if (!t.valid()) {
        return t;
    }
    const handle h = t.frame_handle();
    h.context().executor = move(ex);
    h.context().keep_alive = h.context().executor.acquire_work();
    h.frame_ptr()->flags |= frame_started;
    resume_chain(h);
    return t;
}

/**
 * @brief 分离任务
 * @tparam T 结果类型
 * @param t 任务
 */
template <typename T>
void detach(task<T> t) {
    if (!t.valid()) {
        return;
    }
    const handle h = t.release();
    h.frame_ptr()->flags |= frame_detached | frame_destroy_on_complete | frame_started;
    resume_chain(h);
}

/**
 * @brief 同步等待任务
 * @tparam T 结果类型
 * @param t 任务
 * @return 结果
 */
template <typename T>
T sync_wait(task<T> t) {
    if (!t.valid()) {
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::invalid_argument)));
    }
    if (!t.started()) {
        t = spawn(any_executor(make_inline_executor()), _NEFORCE move(t));
    }
    while (!t.done()) {
        if (frame* f = inner::dequeue_ready()) {
            f->ops->resume(f);
            continue;
        }
        frame_state& state = t.frame_handle().context();
        unique_lock<mutex> lock(state.m);
        if (t.done() || inner::has_ready()) {
            continue;
        }
        state.has_waiter = true;
        state.cv.wait(lock, [&t] { return t.done() || inner::has_ready(); });
        state.has_waiter = false;
    }
    return t.take();
}

/** @} */ // Coroutine

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_FIBER_TASK_HPP__
