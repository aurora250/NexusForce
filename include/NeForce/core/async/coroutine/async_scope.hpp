#ifndef NEFORCE_CORE_ASYNC_COROUTINE_ASYNC_SCOPE_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_ASYNC_SCOPE_HPP__

/**
 * @file async_scope.hpp
 * @brief 任务作用域
 *
 * 拥有并跟踪一组子任务：记录首个错误、可整体取消、join 等待全部退出；
 * 析构等价于取消并阻塞等待。
 */

#include "NeForce/core/async/coroutine/cancellation.hpp"
#ifdef NEFORCE_STANDARD_20
#    include "NeForce/core/async/coroutine/task.hpp"
#    include "NeForce/core/exception/debug.hpp"
#    include "NeForce/core/async/execution/any_executor.hpp"
#    include "NeForce/core/exception/exception_ptr.hpp"
#    include "NeForce/core/memory/shared_ptr.hpp"
#    include "NeForce/core/sync/condition_variable.hpp"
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
 * @class async_scope
 * @brief 任务作用域
 * @note 析构会取消并阻塞等待全部子任务，不得在子任务所在的执行器线程上析构
 */
class NEFORCE_API async_scope {
private:
    struct scope_state;
    struct scope_join_awaiter;

    any_executor executor_;
    cancellation_source source_;
    shared_ptr<scope_state> state_;

    template <typename T>
    static task<void> scope_run(task<T> child, shared_ptr<scope_state> state) {
        try {
            if constexpr (inner::is_result_v<T>) {
                auto value = co_await _NEFORCE move(child);
                if (!value) {
                    async_scope::record_error(state, value.error());
                }
            } else {
                co_await _NEFORCE move(child);
            }
        } catch (...) {
            record_current(state);
        }
        complete(state);
    }

    static void start_one(const shared_ptr<scope_state>& state);
    static void complete(const shared_ptr<scope_state>& state);
    static void record_current(const shared_ptr<scope_state>& state);
    static void record_error(const shared_ptr<scope_state>& state, error_code ec);

public:
    /**
     * @brief 构造作用域
     * @param executor 子任务执行器
     */
    explicit async_scope(any_executor executor);

    async_scope(const async_scope&) = delete;
    async_scope& operator=(const async_scope&) = delete;

    /**
     * @brief 启动并托管一个子任务
     * @tparam T 子任务结果类型
     * @param t 子任务
     */
    template <typename T>
    void spawn(task<T> t) {
        if (!t.valid()) {
            return;
        }
        task<void> wrapper = async_scope::scope_run<T>(_NEFORCE move(t), state_);
        wrapper.set_cancellation_slot(source_.signal().slot());
        start_one(state_);
        detach(_NEFORCE spawn(executor_, move(wrapper)));
    }

    /**
     * @brief 等待全部子任务退出
     * @return 首个错误或空结果
     * @note 取消 join 会先取消全部子任务再等待退出
     */
    task<result<void>> join();

    /**
     * @brief 取消全部子任务
     * @param reason 取消原因
     */
    void cancel(error_code reason = make_cancellation_error());

    /**
     * @brief 取消并等待全部子任务
     */
    ~async_scope();
};

/** @} */ // Coroutine

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_COROUTINE_ASYNC_SCOPE_HPP__
