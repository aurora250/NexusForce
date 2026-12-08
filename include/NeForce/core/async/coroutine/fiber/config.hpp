#ifndef NEFORCE_CORE_ASYNC_COROUTINE_CONFIG_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_CONFIG_HPP__

/**
 * @file config.hpp
 * @brief 有栈协程配置
 *
 * 定义有栈协程的默认栈大小与最小栈大小。
 */

#include "NeForce/core/typeinfo/types.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

/**
 * @defgroup Coroutine 协程
 * @brief 有栈协程组件
 * @{
 */

#ifndef NEFORCE_ASYNC_STACK_SIZE
/**
 * @def NEFORCE_ASYNC_STACK_SIZE
 * @brief 有栈协程默认栈大小
 */
#    define NEFORCE_ASYNC_STACK_SIZE (256UL * 1024UL)
#endif

/**
 * @brief 有栈协程默认栈大小
 */
constexpr size_t default_stack_size = static_cast<size_t>(NEFORCE_ASYNC_STACK_SIZE);

/**
 * @brief 有栈协程最小栈大小
 */
constexpr size_t minimum_stack_size = static_cast<size_t>(16UL) * static_cast<size_t>(1024UL);

/** @} */ // Coroutine

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_CONFIG_HPP__
