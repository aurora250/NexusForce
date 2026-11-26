#ifndef NEFORCE_CORE_ASYNC_EXECUTION_WORK_GUARD_HPP__
#define NEFORCE_CORE_ASYNC_EXECUTION_WORK_GUARD_HPP__

/**
 * @file work_guard.hpp
 * @brief 类型擦除的存活计数句柄
 *
 * 执行器通过 work_handle 暴露"还有未完成工作"的计数，使事件循环在任务挂起期间
 * 不会因空闲而退出。句柄无分配，析构时递减计数。
 */

#include "NeForce/core/config/c++config.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup WorkGuard 存活计数
 * @brief 阻止事件循环空闲退出
 * @{
 */

/**
 * @class work_handle
 * @brief 类型擦除的存活计数句柄
 *
 * 由执行器的 acquire_work() 返回；移动语义，析构时调用释放函数。
 * 不持有分配，拷贝语义被禁用。
 */
class work_handle {
public:
    /**
     * @brief 构造空句柄
     */
    work_handle() noexcept = default;

    /**
     * @brief 构造句柄
     * @param context 执行上下文指针
     * @param release 释放函数，析构时调用
     */
    work_handle(void* context, void (*release)(void*) noexcept) noexcept :
    context_(context),
    release_(release) {}

    work_handle(const work_handle&) = delete;
    work_handle& operator=(const work_handle&) = delete;

    /**
     * @brief 移动构造
     * @param other 源句柄
     */
    work_handle(work_handle&& other) noexcept :
    context_(other.context_),
    release_(other.release_) {
        other.context_ = nullptr;
        other.release_ = nullptr;
    }

    /**
     * @brief 移动赋值
     * @param other 源句柄
     * @return 自身引用
     */
    work_handle& operator=(work_handle&& other) noexcept {
        if (this != &other) {
            reset();
            context_ = other.context_;
            release_ = other.release_;
            other.context_ = nullptr;
            other.release_ = nullptr;
        }
        return *this;
    }

    /**
     * @brief 析构，释放计数
     */
    ~work_handle() { reset(); }

    /**
     * @brief 释放计数并置空
     */
    void reset() noexcept {
        if (release_ != nullptr) {
            release_(context_);
            release_ = nullptr;
            context_ = nullptr;
        }
    }

    /**
     * @brief 检查句柄是否有效
     * @return 有效返回 true
     */
    explicit operator bool() const noexcept { return release_ != nullptr; }

private:
    void* context_{nullptr};                    ///< 执行上下文
    void (*release_)(void*) noexcept {nullptr}; ///< 释放函数
};

/** @} */ // WorkGuard

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_EXECUTION_WORK_GUARD_HPP__
