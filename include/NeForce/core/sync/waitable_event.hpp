#ifndef NEFORCE_CORE_SYNC_WAITABLE_EVENT_HPP__
#define NEFORCE_CORE_SYNC_WAITABLE_EVENT_HPP__

/**
 * @file waitable_event.hpp
 * @brief 可等待事件同步原语
 *
 * 此文件提供了可等待事件，支持手动重置和自动重置两种模式，可用于线程间同步。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/memory/unique_ptr.hpp"
#include "NeForce/core/numeric/numeric_traits.hpp"
#include "NeForce/core/time/duration.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup WaitableEvent 可等待事件
 * @brief 可等待事件实现
 * @{
 */

/**
 * @class waitable_event
 * @brief 可等待事件类
 *
 * 提供线程同步的事件对象，使用场景：
 * - 线程间通知
 * - 生产者-消费者模式
 * - 工作队列通知
 */
class NEFORCE_API waitable_event {
public:
    /**
     * @enum type
     * @brief 事件类型枚举
     */
    enum class type {
        manual_reset, ///< 手动重置，多个等待线程都会被唤醒，需要手动reset
        auto_reset    ///< 自动重置，只唤醒一个等待线程，之后自动重置为无信号
    };

private:
    struct impl;
    unique_ptr<impl> impl_;

    atomic<bool> signaled_; ///< 事件置位状态
    type type_;             ///< 事件类型

public:
    /**
     * @brief 构造函数
     * @param initial_state 初始信号状态
     * @param t 事件类型
     * @throws system_exception 创建失败时抛出
     */
    explicit waitable_event(bool initial_state = false, type t = type::auto_reset);

    /**
     * @brief 析构函数
     */
    ~waitable_event();

    waitable_event(const waitable_event&) = delete;
    waitable_event& operator=(const waitable_event&) = delete;

    /**
     * @brief 移动构造函数
     * @param other 源对象
     */
    waitable_event(waitable_event&& other) noexcept;

    /**
     * @brief 移动赋值运算符
     * @param other 源对象
     * @return 自身引用
     */
    waitable_event& operator=(waitable_event&& other) noexcept;

    /**
     * @brief 设置事件为有信号状态
     *
     * 唤醒等待该事件的线程。
     */
    void set() noexcept;

    /**
     * @brief 重置事件为无信号状态
     */
    void reset() noexcept;

    /**
     * @brief 等待事件变为有信号状态
     * @param timeout 超时时间，默认无限等待
     * @return 等待是否成功
     *
     * 阻塞当前线程直到事件被设置或超时。
     * 对于自动重置事件，唤醒后事件自动重置。
     * 对于手动重置事件，唤醒后事件保持有信号状态。
     */
    bool wait(milliseconds timeout = milliseconds{-1});

    /**
     * @brief 尝试获取事件（非阻塞）
     * @return 事件是否已处于有信号状态
     *
     * 对于自动重置事件，成功时自动重置为无信号状态。
     */
    bool try_wait();

    /**
     * @brief 查询事件是否处于有信号状态
     * @return 是否已设置
     */
    NEFORCE_NODISCARD bool is_set() const noexcept;

    /**
     * @brief 获取事件类型
     * @return 事件类型
     */
    NEFORCE_NODISCARD type event_type() const noexcept { return type_; }

    /**
     * @brief 获取原生事件句柄
     * @return 原生句柄
     * @note 仅 Windows 提供事件句柄
     */
    NEFORCE_NODISCARD void* native_handle() const noexcept;
};

/** @} */ // SystemEvent

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_SYNC_WAITABLE_EVENT_HPP__
