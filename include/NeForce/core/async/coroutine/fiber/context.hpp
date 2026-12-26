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

class context;

#ifdef NEFORCE_PLATFORM_POSIX
#    define NEFORCE_CORO_DIRECT_TLS 1
extern NEFORCE_API thread_local context* current_context_ __attribute__((tls_model("initial-exec")));
#endif


/**
 * @struct context_record
 * @brief 保存协程栈指针的内部记录
 */
struct context_record {
    void* sp{nullptr}; ///< 已保存的栈指针
};

/**
 * @struct forced_unwind
 * @brief 强制展开标记
 */
struct NEFORCE_API forced_unwind {
    ~forced_unwind() = default;
};

NEFORCE_C_API void coro_context_entry(void* p, void* caller_sp);
NEFORCE_C_API void* coro_context_jump(void* to_sp) noexcept;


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
     * @throws system_exception 并发恢复
     */
    void resume() {
        if (record_ == nullptr || finished_) {
            return;
        }
#if defined(NEFORCE_CORO_DIRECT_TLS)
        context*& slot = current_context_;
#else
        context*& slot = local_context();
#endif
        context* const previous = slot;
        slot = this;
        if (!started_) {
            started_ = true;
            record_->sp = initial_sp_;
        }
#ifdef NEFORCE_PLATFORM_WINDOWS
        const stack_limits saved_limits = enter_stack_limits();
#endif
        record_->sp = coro_context_jump(record_->sp);
        slot = previous;
#ifdef NEFORCE_PLATFORM_WINDOWS
        leave_stack_limits(saved_limits);
#endif
    }

    /**
     * @brief 从当前上下文切回调用者
     * @throws system_exception 不在协程上下文中
     * @throws forced_unwind 已请求展开
     */
    static void suspend() {
#if defined(NEFORCE_CORO_DIRECT_TLS)
        context* self = current_context_;
#else
        context* self = local_context();
#endif
        if (self == nullptr) {
            suspend_fail();
        }
        self->caller_sp_ = coro_context_jump(self->caller_sp_);
        if (self->unwind_) {
            self->unwind_ = false;
            self->unwind_fail();
        }
    }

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
    struct stack_limits {
        void* base;
        void* limit;
    };

    friend void coro_context_entry(void* p, void* caller_sp);

    void release() noexcept;
    void patch_initial_self() noexcept;
    static context*& local_context() noexcept;
    NEFORCE_NORETURN static void resume_fail();
    NEFORCE_NORETURN static void suspend_fail();
    NEFORCE_NORETURN void unwind_fail();
#ifdef NEFORCE_PLATFORM_WINDOWS
    stack_limits enter_stack_limits() noexcept;
    static void leave_stack_limits(stack_limits saved) noexcept;
#endif

    context_record* record_{nullptr}; ///< 上下文记录
    void* caller_sp_{nullptr};        ///< 调用者栈指针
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
