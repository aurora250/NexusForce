#ifndef NEFORCE_CORE_ASYNC_COROUTINE_FIBER_CONTEXT_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_FIBER_CONTEXT_HPP__

/**
 * @file context.hpp
 * @brief 有栈协程上下文
 *
 * context 负责保存/恢复执行位置。
 */

#include "NeForce/core/async/coroutine/fiber/stack.hpp"
#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/exception/exception_ptr.hpp"
#include "NeForce/core/functional/function.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

/**
 * @addtogroup Coroutine 协程
 * @{
 */

struct context_record;

/**
 * @struct forced_unwind
 * @brief 强制展开标记
 */
struct forced_unwind {
    ~forced_unwind() = default;
};

NEFORCE_C_API void coro_context_entry(void* p, void* caller_sp);

/**
 * @class context
 * @brief 栈上下文
 */
class NEFORCE_API context {
public:
    /**
     * @brief 协程入口类型
     */
    using entry_type = function<void()>;

    static constexpr size_t default_stack_size = ::neforce::fiber::default_stack_size; ///< 默认栈大小
    static constexpr size_t minimum_stack_size = ::neforce::fiber::minimum_stack_size; ///< 最小栈大小

public:
    context() noexcept = default;
    ~context();

    context(context&& other) noexcept;
    context& operator=(context&& other) noexcept;

    context(const context&) = delete;
    context& operator=(const context&) = delete;

    /**
     * @brief 创建上下文
     * @param entry 入口
     * @param stack_size 栈大小
     * @return 上下文
     * @throws system_exception 栈或记录分配失败
     */
    static context make(entry_type entry, size_t stack_size = default_stack_size);

    /**
     * @brief 检查上下文是否有效
     * @return 有效返回 true
     */
    NEFORCE_NODISCARD bool valid() const noexcept { return record_ != nullptr; }

    /**
     * @brief 检查是否已启动
     * @return 已启动返回 true
     */
    NEFORCE_NODISCARD bool started() const noexcept { return started_; }

    /**
     * @brief 检查是否已结束
     * @return 已结束返回 true
     */
    NEFORCE_NODISCARD bool finished() const noexcept { return finished_; }

    /**
     * @brief 获取栈大小
     * @return 可写区大小
     */
    NEFORCE_NODISCARD size_t stack_size() const noexcept { return stack_.size; }

    /**
     * @brief 切入本上下文，直到挂起或结束
     * @throws system_exception 并发恢复或平台不支持
     */
    void resume();

    /**
     * @brief 从当前上下文切回调用者
     * @throws system_exception 不在协程上下文中
     * @throws forced_unwind 已请求展开
     */
    static void suspend();

    /**
     * @brief 获取当前上下文
     * @return 当前上下文，普通线程栈返回 nullptr
     */
    NEFORCE_NODISCARD static context* current() noexcept;

    /**
     * @brief 请求下次挂起时展开
     */
    void request_unwind() noexcept { unwind_ = true; }

    /**
     * @brief 获取入口异常
     * @return 入口捕获的异常
     */
    NEFORCE_NODISCARD exception_ptr exception() const noexcept { return exception_; }

private:
    friend void coro_context_entry(void* p, void* caller_sp);
    void release() noexcept;
    void patch_initial_self() noexcept;
    static context*& local_context() noexcept;

    context_record* record_{nullptr}; ///< 上下文记录
    void* caller_sp_{nullptr};        ///< 调用者栈指针（传值 ABI 后端使用）
    void* initial_sp_{nullptr};       ///< 首帧栈指针
    stack_block stack_;               ///< 栈块
    entry_type entry_;                ///< 入口
    bool started_{false};             ///< 是否已启动
    bool finished_{false};            ///< 是否已结束
    bool unwind_{false};              ///< 是否请求展开
    atomic<bool> running_{false};     ///< 是否有线程正在恢复
    exception_ptr exception_;         ///< 入口异常
};

/** @} */ // Coroutine

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_FIBER_CONTEXT_HPP__
