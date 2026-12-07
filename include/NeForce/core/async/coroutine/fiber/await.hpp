#ifndef NEFORCE_CORE_ASYNC_COROUTINE_AWAIT_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_AWAIT_HPP__

/**
 * @file await.hpp
 * @brief 等待器协议与挂起仲裁
 */

#include "NeForce/core/async/coroutine/fiber/frame.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

/**
 * @addtogroup Coroutine 协程
 * @{
 */

/**
 * @brief 启动一次等待并完成挂起仲裁
 * @tparam Awaiter 等待器类型
 * @param parent 父帧
 * @param awaiter 等待器
 * @return 需要挂起返回 true，已同步完成返回 false
 */
template <typename Awaiter>
bool start_await(frame* parent, Awaiter& awaiter) {
    if (parent == nullptr) {
        return false;
    }
    parent->state.status.store(static_cast<uint32_t>(frame_status::suspending), memory_order_release);
    if (!awaiter.await_suspend(handle(parent))) {
        parent->state.status.store(static_cast<uint32_t>(frame_status::running), memory_order_release);
        return false;
    }
    auto expected = static_cast<uint32_t>(frame_status::suspending);
    if (parent->state.status.compare_exchange_strong(expected, static_cast<uint32_t>(frame_status::suspended),
                                                     memory_order_acq_rel)) {
        return true;
    }
    parent->state.status.store(static_cast<uint32_t>(frame_status::running), memory_order_release);
    return false;
}

/**
 * @brief 判断等待器是否已完成
 * @tparam Awaiter 等待器类型
 * @param awaiter 等待器
 * @return 已完成返回 true
 */
template <typename Awaiter>
NEFORCE_NODISCARD bool await_ready(Awaiter& awaiter) {
    return awaiter.await_ready();
}

/**
 * @brief 取等待器结果
 * @tparam Awaiter 等待器类型
 * @param awaiter 等待器
 * @return 结果
 */
template <typename Awaiter>
auto await_resume(Awaiter& awaiter) -> decltype(awaiter.await_resume()) {
    return awaiter.await_resume();
}

/** @} */ // Coroutine

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_AWAIT_HPP__
