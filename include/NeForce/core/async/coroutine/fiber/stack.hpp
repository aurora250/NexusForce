#ifndef NEFORCE_CORE_ASYNC_COROUTINE_FIBER_STACK_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_FIBER_STACK_HPP__

/**
 * @file stack.hpp
 * @brief 有栈协程的栈分配
 */

#include "NeForce/core/async/coroutine/fiber/config.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

/**
 * @addtogroup Coroutine 协程
 * @{
 */

/**
 * @struct stack_block
 * @brief 一段已分配的协程栈
 */
struct stack_block {
    void* base{nullptr};       ///< 可写区低地址
    size_t size{0};            ///< 可写区大小
    void* allocation{nullptr}; ///< 原始映射基址
    size_t allocation_size{0}; ///< 原始映射大小
};

/**
 * @class stack_allocator
 * @brief 栈分配器接口
 */
class NEFORCE_API stack_allocator {
public:
    virtual ~stack_allocator() = default;

    /**
     * @brief 分配一段至少 minimum 字节的栈
     * @param minimum 最小可写区大小
     * @return 栈块
     */
    virtual stack_block allocate(size_t minimum) = 0;

    /**
     * @brief 释放栈块
     * @param block 栈块
     */
    virtual void release(stack_block block) noexcept = 0;
};

/**
 * @class virtual_stack_allocator
 * @brief 基于平台虚拟内存的栈分配器
 */
class NEFORCE_API virtual_stack_allocator final : public stack_allocator {
public:
    /**
     * @brief 分配守卫页 + 可读写页
     * @param minimum 最小可写区大小
     * @return 栈块
     * @throws system_exception 平台虚拟内存分配失败
     */
    stack_block allocate(size_t minimum) override;

    /**
     * @brief 释放映射
     * @param block 栈块
     */
    void release(stack_block block) noexcept override;
};

/** @} */ // Coroutine

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_FIBER_STACK_HPP__
