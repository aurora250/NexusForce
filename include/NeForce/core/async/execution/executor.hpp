#ifndef NEFORCE_CORE_ASYNC_EXECUTION_EXECUTOR_HPP__
#define NEFORCE_CORE_ASYNC_EXECUTION_EXECUTOR_HPP__

/**
 * @file executor.hpp
 * @brief 多态执行器抽象
 *
 * 类型擦除的执行器包装，可持有 reactor::executor、strand、thread_pool 或任何满足 executor 概念的类型。
 */

#include "NeForce/core/async/execution/work_guard.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup Executor 执行器
 * @brief 多态执行器抽象
 * @{
 */

/**
 * @class executor
 * @brief 多态执行器
 *
 * 任意拥有一个可调用 execute(handler_type) 方法的类型都可以通过模板构造函数包装为 executor。
 */
class executor {
public:
    using handler_type = function<void()>; ///< handler 类型

    /**
     * @brief 执行器概念基类
     */
    struct executor_base {
        virtual ~executor_base() = default;
        virtual void execute(handler_type handler) = 0;
    };

private:
    shared_ptr<executor_base> exec_;

public:
    executor() = default;

    /**
     * @brief 从任意满足 executor 概念的类型构造
     * @tparam Exec 包装的执行器类型
     * @param exec 要包装的执行器实例
     */
    template <typename Exec, enable_if_t<!is_same_v<decay_t<Exec>, executor>, int> = 0>
    executor(Exec exec) {
        struct wrapper final : executor_base {
            Exec exec;
            explicit wrapper(Exec e) :
            exec(_NEFORCE move(e)) {}
            void execute(handler_type handler) override { exec.execute(move(handler)); }
        };
        exec_ = _NEFORCE make_shared<wrapper>(_NEFORCE move(exec));
    }

    /**
     * @brief 投递 handler 到执行器
     * @param handler 要执行的 handler
     */
    void execute(handler_type handler) const {
        if (exec_) {
            exec_->execute(move(handler));
        }
    }

    /**
     * @brief 投递 handler 到执行器
     * @param handler 要执行的 handler
     */
    void post(handler_type handler) const { execute(move(handler)); }

    /**
     * @brief 检查执行器是否有效
     */
    explicit operator bool() const noexcept { return static_cast<bool>(exec_); }

    /**
     * @brief 相等比较
     */
    NEFORCE_NODISCARD bool operator==(const executor& other) const noexcept { return exec_ == other.exec_; }

    /**
     * @brief 不等比较
     */
    NEFORCE_NODISCARD bool operator!=(const executor& other) const noexcept { return exec_ != other.exec_; }
};

/**
 * @brief 向执行器投递 handler
 * @tparam Executor 执行器类型
 * @param ex 执行器
 * @param handler 要执行的 handler
 *
 * 统一的 post 语义，handler 在 ex 的上下文中异步执行。
 */
template <typename Executor>
void post(Executor& ex, function<void()> handler) {
    ex.execute(move(handler));
}


/**
 * @class inline_executor
 * @brief 在调用线程上同步执行
 *
 * execute 立即执行 handler；不支持定时。
 */
class inline_executor {
public:
    /**
     * @brief 立即执行 handler
     * @param handler 要执行的回调
     * @return 恒为 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool execute(function<void()> handler) const {
        handler();
        return true;
    }

    /**
     * @brief 不支持定时
     * @return 恒为 false
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool schedule_at(time_point<steady_clock> /*unused*/, function<void()> /*unused*/) const { return false; }

    /**
     * @brief 始终在调用线程执行
     * @return 恒为 true
     */
    NEFORCE_NODISCARD bool running_in_this_thread() const noexcept { return true; }

    /**
     * @brief 无存活计数
     * @return 空句柄
     */
    NEFORCE_NODISCARD work_handle acquire_work() const { return {}; }
};

/**
 * @brief 获取进程级内联执行器
 * @return 内联执行器引用
 */
inline inline_executor& get_inline_executor() noexcept {
    static inline_executor executor;
    return executor;
}


/// @cond
NEFORCE_BEGIN_INNER__
template <typename T, typename = void>
struct __is_executor_impl : false_type {};

template <typename T>
struct __is_executor_impl<T, void_t<decltype(declval<T&>().execute(declval<function<void()>>()))>> : true_type {};
NEFORCE_END_INNER__
/// @endcond

/**
 * @brief 判断类型是否为执行器
 * @tparam T 待检测类型
 */
template <typename T>
struct is_executor : inner::__is_executor_impl<decay_t<T>> {};

/**
 * @var is_executor_v
 * @brief is_executor的便捷变量模板
 */
template <typename T>
NEFORCE_INLINE17 constexpr bool is_executor_v = is_executor<T>::value;

/** @} */ // Executor

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_EXECUTION_EXECUTOR_HPP__
