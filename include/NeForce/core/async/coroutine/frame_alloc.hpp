#ifndef NEFORCE_CORE_ASYNC_COROUTINE_FRAME_ALLOC_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_FRAME_ALLOC_HPP__

/**
 * @file frame_alloc.hpp
 * @brief 协程帧分配器
 */

#include "NeForce/core/typeinfo/types.hpp"
#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_NAMESPACE__

/**
 * @struct coroutine_frame_alloc
 * @brief 协程帧分配器基类
 * @warning 协程帧按 64 字节对齐，协程体内不要使用对齐要求超过 64 字节的局部对象
 */
struct NEFORCE_API coroutine_frame_alloc {
    /**
     * @brief 分配协程帧
     * @param size 帧大小
     * @return 对齐到 64 字节的帧地址
     * @throws allocate_exception 分配失败时抛出
     */
    static void* operator new(size_t size);

    /**
     * @brief 释放协程帧
     * @param ptr 帧地址
     * @param size 帧大小
     */
    static void operator delete(void* ptr, size_t size) noexcept;
};

NEFORCE_END_NAMESPACE__
#endif
#endif
