#ifndef NEFORCE_CORE_ASYNC_COROUTINE_FIBER_FIBER_FRAME_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_FIBER_FIBER_FRAME_HPP__

/**
 * @file fiber_frame.hpp
 * @brief 有栈协程帧
 *
 * fiber_frame 持有一个 context 与用户任务体，任务体在独立栈上运行。
 */

#include "NeForce/core/async/coroutine/fiber/await.hpp"
#include "NeForce/core/async/coroutine/fiber/config.hpp"
#include "NeForce/core/async/coroutine/fiber/context.hpp"
#include "NeForce/core/async/coroutine/fiber/frame.hpp"
#include "NeForce/core/async/coroutine/fiber/result_slot.hpp"
#include "NeForce/core/async/coroutine/fiber/task.hpp"
#include "NeForce/core/exception/errc.hpp"
#include "NeForce/core/exception/system_exception.hpp"
#include "NeForce/core/typeinfo/type_traits.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

/**
 * @addtogroup Coroutine 协程
 * @{
 */

/**
 * @brief 当前线程正在运行的有栈帧
 * @return 帧引用
 */
inline frame*& current_frame_slot() noexcept {
    thread_local frame* value = nullptr;
    return value;
}

/**
 * @class fiber_frame
 * @brief 有栈协程帧
 * @tparam F 任务体类型
 * @tparam T 结果类型
 */
template <typename F, typename T>
struct fiber_frame : frame {
    using value_type = T; ///< 结果类型

public:
    context ctx;                    ///< 栈上下文
    F fn;                           ///< 任务体
    inner::result_slot<T> result{}; ///< 结果与异常

public:
    /**
     * @brief 构造帧并创建上下文
     * @param function 任务体
     */
    explicit fiber_frame(F function) :
    frame(&table()),
    fn(_NEFORCE move(function)) {
        ctx = context::make([this] { run(); });
    }

    /**
     * @brief 获取操作表
     * @return 操作表
     */
    static const frame_ops& table() {
        static constexpr frame_ops value = {&fiber_frame::resume_op, &fiber_frame::destroy_op,
                                            &fiber_frame::request_cancel_op, &fiber_frame::done_op,
                                            &fiber_frame::take_op};
        return value;
    }

    /**
     * @brief 执行任务体
     */
    void run() { run_impl<T>(); }

    /**
     * @brief 推进有栈协程
     * @param f 帧
     */
    static void resume_op(frame* f) {
        auto* self = static_cast<fiber_frame*>(f);
        frame* previous = current_frame_slot();
        current_frame_slot() = f;
        self->ctx.resume();
        current_frame_slot() = previous;
        if (!self->ctx.finished()) {
            return;
        }
        auto status = frame_status::completed;
        if (self->ctx.exception()) {
            self->state.exception = self->ctx.exception();
            status = frame_status::failed;
        } else if ((f->flags & frame_cancel_requested) != 0U) {
            status = frame_status::cancelled;
        }
        f->state.status.store(static_cast<uint32_t>(status));
        inner::notify_parent(f);
    }

    /**
     * @brief 请求取消
     * @param f 帧
     */
    static void request_cancel_op(frame* f) {
        f->flags |= frame_cancel_requested;
        auto* self = static_cast<fiber_frame*>(f);
        self->ctx.request_unwind();
        auto expected = static_cast<uint32_t>(frame_status::suspended);
        if (f->state.status.compare_exchange_strong(expected, static_cast<uint32_t>(frame_status::ready))) {
            inner::enqueue_ready(f);
        }
    }

    /**
     * @brief 检查是否完成
     */
    static bool done_op(const frame* f) { return is_terminal(static_cast<frame_status>(f->state.status.load())); }

    /**
     * @brief 移出结果
     */
    static void take_op(frame* f, void* out) { static_cast<fiber_frame*>(f)->result.take(out); }

    /**
     * @brief 按精确类型销毁
     */
    static void destroy_op(frame* f) { delete static_cast<fiber_frame*>(f); }

private:
    template <typename U>
    enable_if_t<!is_void<U>::value> run_impl() {
        result.set_value(fn());
        return;
    }

    template <typename U>
    enable_if_t<is_void<U>::value> run_impl() {
        fn();
        result.set_value();
        return;
    }
};


/**
 * @class fiber_task_frame
 * @brief 有栈任务体基类
 * @tparam Derived 用户任务类型
 * @tparam T 结果类型
 */
template <typename Derived, typename T>
struct fiber_task_frame {
    using value_type = T; ///< 结果类型
};


/**
 * @brief 等待一个等待器
 * @tparam Awaiter 等待器类型
 * @param awaiter 等待器
 * @return 结果
 * @throws system_exception 不在有栈协程上下文中
 */
template <typename Awaiter>
auto fiber_await(Awaiter&& awaiter) -> decltype(awaiter.await_resume()) {
    if (awaiter.await_ready()) {
        return awaiter.await_resume();
    }
    frame* parent = current_frame_slot();
    if (parent == nullptr) {
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::invalid_argument)));
    }
    if (start_await(parent, awaiter)) {
        context::suspend();
    }
    return awaiter.await_resume();
}

/**
 * @brief 构造有栈任务
 * @tparam F 任务体类型
 * @param function 任务体
 * @return 任务
 */
template <typename F>
task<typename F::value_type> make_fiber_task(F function) {
    return task<typename F::value_type>::from_handle(
            handle(new fiber_frame<F, typename F::value_type>(_NEFORCE move(function))));
}


/**
 * @struct fiber_body
 * @brief 把可调用对象包装为有栈任务体
 * @tparam R 结果类型
 * @tparam F 可调用类型
 */
template <typename R, typename F>
struct fiber_body {
    using value_type = R; ///< 结果类型

    F fn; ///< 任务体

    /**
     * @brief 执行任务体
     * @return 结果
     */
    R operator()() { return fn(); }
};

/**
 * @brief 由可调用对象构造有栈任务
 * @tparam R 结果类型
 * @tparam F 可调用类型
 * @param function 任务体
 * @return 任务
 */
template <typename R, typename F>
task<R> run(F&& function) {
    using body_type = fiber_body<R, decay_t<F>>;
    return make_fiber_task(body_type{_NEFORCE forward<F>(function)});
}

/** @} */ // Coroutine

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_FIBER_FIBER_FRAME_HPP__
