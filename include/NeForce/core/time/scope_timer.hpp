#ifndef NEFORCE_CORE_TIME_SCOPE_TIMER_HPP__
#define NEFORCE_CORE_TIME_SCOPE_TIMER_HPP__

/**
 * @file scope_timer.hpp
 * @brief 作用域计时器
 *
 * 此文件提供了基于单调时钟的作用域计时器。
 */

#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup ScopedTimer 作用域计时器
 * @brief 作用域结束时自动记录单调耗时
 * @{
 */

/**
 * @class basic_scope_timer
 * @brief 基于指定时钟的作用域计时器
 * @tparam Clock 提供 now()、duration 与 time_point 的时钟类型
 *
 * 构造时记录起始时间，析构时把从起始到析构的耗时写入目标。
 * 计时使用单调时钟，不抛异常、不分配内存，可安全用于异常展开路径。
 */
template <typename Clock>
class basic_scope_timer {
public:
    using clock = Clock;                           ///< 时钟类型
    using duration = typename Clock::duration;     ///< 耗时类型
    using time_point = typename Clock::time_point; ///< 时间点类型

    /**
     * @brief 构造计时器并开始计时
     * @param elapsed 析构时写入耗时结果的外部对象
     */
    explicit basic_scope_timer(duration& elapsed) noexcept :
    start_(Clock::now()),
    elapsed_(&elapsed) {}

    basic_scope_timer(const basic_scope_timer&) = delete;
    basic_scope_timer& operator=(const basic_scope_timer&) = delete;
    basic_scope_timer(basic_scope_timer&&) = delete;
    basic_scope_timer& operator=(basic_scope_timer&&) = delete;

    /**
     * @brief 析构时记录耗时
     */
    ~basic_scope_timer() noexcept { *elapsed_ = elapsed(); }

    /**
     * @brief 获取从起始时间到当前的耗时
     * @return 单调耗时
     */
    NEFORCE_NODISCARD duration elapsed() const noexcept { return Clock::now() - start_; }

    /**
     * @brief 重置起始时间
     */
    void reset() noexcept { start_ = Clock::now(); }

private:
    time_point start_;
    duration* elapsed_;
};

/**
 * @using scoped_timer
 * @brief 基于 steady_clock 的作用域计时器
 */
using scope_timer = basic_scope_timer<steady_clock>;

/** @} */ // ScopedTimer

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_TIME_SCOPE_TIMER_HPP__
