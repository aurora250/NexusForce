#ifndef NEFORCE_CORE_THREAD_SCOPE_THREAD_HPP__
#define NEFORCE_CORE_THREAD_SCOPE_THREAD_HPP__

/**
 * @file scope_thread.hpp
 * @brief 作用域线程
 *
 * 此文件提供了作用域线程的实现，支持自动停止和清理。
 */

#include "NeForce/core/async/coroutine/cancellation.hpp"
#include "NeForce/core/thread/thread.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup Thread 线程
 * @brief 线程管理和相关操作
 * @{
 */

/**
 * @class scope_thread
 * @brief 作用域线程类
 *
 * 提供自动取消和清理功能，在析构时会自动请求取消并等待线程结束，避免资源泄漏。
 */
class scope_thread {
public:
    using id = thread::id;                                 ///< 线程ID类型
    using native_handle_type = thread::native_handle_type; ///< 原生句柄类型

private:
    template <typename Callable, typename Object, typename... Args>
    static constexpr bool pmf_expects_cancellation_slot =
            conjunction_v<is_member_function_pointer<remove_reference_t<Callable>>,
                          is_invocable<Callable, Object, cancellation_slot, Args...>>;

    cancellation_source cancellation_source_;
    thread thread_;

    template <typename Callable, typename Object, typename... Args,
              enable_if_t<pmf_expects_cancellation_slot<Callable, Object, Args...>, int> = 0>
    static thread create(cancellation_source& source, Callable func, Object&& object, Args&&... args) {
        return thread{func, _NEFORCE forward<Object>(object), source.signal().slot(), _NEFORCE forward<Args>(args)...};
    }

    template <typename Callable, typename... Args,
              enable_if_t<!is_member_function_pointer_v<remove_reference_t<Callable>> &&
                                  is_invocable_v<decay_t<Callable>, cancellation_slot, decay_t<Args>...>,
                          int> = 0>
    static thread create(cancellation_source& source, Callable func, Args&&... args) {
        return thread{_NEFORCE forward<Callable>(func), source.signal().slot(), _NEFORCE forward<Args>(args)...};
    }

    template <typename Callable, typename... Args,
              enable_if_t<!is_member_function_pointer_v<remove_reference_t<Callable>> &&
                                  !is_invocable_v<decay_t<Callable>, cancellation_slot, decay_t<Args>...>,
                          int> = 0>
    static thread create(cancellation_source& /*unused*/, Callable func, Args&&... args) {
        static_assert(is_invocable_v<decay_t<Callable>, decay_t<Args>...>,
                      "jthread arguments must be invocable after conversion to rvalues");
        return thread{_NEFORCE forward<Callable>(func), _NEFORCE forward<Args>(args)...};
    }

public:
    /**
     * @brief 默认构造函数
     *
     * 创建一个不表示任何线程的scope_thread对象。
     */
    scope_thread() noexcept = default;

    /**
     * @brief 构造函数
     * @tparam Callable 可调用类型
     * @tparam Args 参数类型
     * @param func 要在线程中执行的函数
     * @param args 传递给函数的参数
     *
     * 创建新线程并开始执行。如果函数接受 cancellation_slot 参数，会自动传递。
     */
    template <typename Callable, typename... Args,
              typename = enable_if_t<!is_same_v<remove_cvref_t<Callable>, scope_thread>>>
    explicit scope_thread(Callable&& func, Args&&... args) :
    thread_{this->create(cancellation_source_, _NEFORCE forward<Callable>(func), _NEFORCE forward<Args>(args)...)} {}

    scope_thread(const scope_thread&) = delete;            ///< 禁止拷贝构造
    scope_thread& operator=(const scope_thread&) = delete; ///< 禁止拷贝赋值

    /**
     * @brief 移动构造函数
     * @param other 要移动的scope_thread
     */
    scope_thread(scope_thread&& other) noexcept = default;

    /**
     * @brief 移动赋值运算符
     * @param other 要移动的scope_thread
     * @return 当前对象的引用
     */
    scope_thread& operator=(scope_thread&& other) noexcept {
        scope_thread(move(other)).swap(*this);
        return *this;
    }

    /**
     * @brief 析构函数
     *
     * 如果线程可被等待结束，自动请求取消并等待线程结束。
     */
    ~scope_thread() {
        if (joinable()) {
            cancel();
            join();
        }
    }

    /**
     * @brief 交换两个scope_thread对象
     * @param other 要交换的scope_thread
     */
    void swap(scope_thread& other) noexcept {
        _NEFORCE swap(cancellation_source_, other.cancellation_source_);
        _NEFORCE swap(thread_, other.thread_);
    }

    /**
     * @brief 检查线程是否可被等待
     * @return 是否可被等待
     */
    NEFORCE_NODISCARD bool joinable() const noexcept { return thread_.joinable(); }

    /**
     * @brief 等待线程结束
     *
     * 阻塞当前线程，直到目标线程执行完成。
     */
    void join() { thread_.join(); }

    /**
     * @brief 分离线程
     *
     * 允许线程独立执行，不再与其关联。
     * 分离后不能再加入或请求停止。
     */
    void detach() { thread_.detach(); }

    /**
     * @brief 获取线程ID
     * @return 线程ID
     */
    NEFORCE_NODISCARD id get_id() const noexcept { return thread_.get_id(); }

    /**
     * @brief 获取原生线程句柄
     * @return 原生线程句柄
     */
    NEFORCE_NODISCARD native_handle_type native_handle() const { return thread_.native_handle(); }

    /**
     * @brief 获取取消源
     * @return 关联的取消源
     */
    NEFORCE_NODISCARD cancellation_source get_cancellation_source() const noexcept { return cancellation_source_; }

    /**
     * @brief 创建一个取消槽
     * @return 关联到本线程取消源的新槽
     */
    NEFORCE_NODISCARD cancellation_slot get_cancellation_slot() const { return cancellation_source_.signal().slot(); }

    /**
     * @brief 请求线程取消
     *
     * 线程可以通过检查传入的取消槽来响应取消请求。
     */
    void cancel() noexcept { cancellation_source_.cancel(); }

    /**
     * @brief 检查是否已请求取消
     * @return 已取消返回 true
     */
    NEFORCE_NODISCARD bool is_cancelled() const noexcept { return cancellation_source_.is_cancelled(); }
};

/** @} */ // Thread

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_THREAD_SCOPE_THREAD_HPP__
