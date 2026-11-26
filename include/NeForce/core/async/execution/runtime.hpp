#ifndef NEFORCE_CORE_ASYNC_EXECUTION_RUNTIME_HPP__
#define NEFORCE_CORE_ASYNC_EXECUTION_RUNTIME_HPP__

/**
 * @file runtime.hpp
 * @brief 组合运行时
 *
 * 组合 reactor、thread_pool 与定时器，
 * execute 投递到工作线程，schedule_at 由 reactor 定时后转发到工作线程。
 */

#include "NeForce/core/async/execution/any_executor.hpp"
#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/async/execution/thread_pool.hpp"
#include "NeForce/core/time/duration.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup Runtime 组合运行时
 * @brief 默认执行上下文
 * @{
 */

/**
 * @class runtime
 * @brief 组合运行时 reactor + worker + timer
 */
class NEFORCE_API runtime {
public:
    /**
     * @struct options
     * @brief 运行时配置
     */
    struct options {
        size_t io_threads = 1;                                  ///< io 线程数
        size_t worker_threads = 0;                              ///< 工作线程数，0 时表示 4
        reactor::backend backend = reactor::backend::readiness; ///< 事件循环后端
    };

    /**
     * @class executor
     * @brief 运行时执行器
     */
    class executor {
    public:
        /**
         * @brief 构造执行器
         * @param owner 运行时
         */
        explicit executor(runtime& owner) noexcept :
        owner_(&owner) {}

        /**
         * @brief 投递 handler 到工作线程
         * @param handler 要执行的回调
         * @return 接受返回 true
         */
        // NOLINTNEXTLINE(modernize-use-nodiscard)
        bool execute(function<void()> handler) const {
            static_cast<void>(owner_->pool_.submit_task(move(handler)));
            return true;
        }

        /**
         * @brief 在指定时间点投递 handler
         * @param when 绝对时间点
         * @param handler 要执行的回调
         * @return 接受返回 true
         */
        // NOLINTNEXTLINE(modernize-use-nodiscard)
        bool schedule_at(time_point<steady_clock> when, function<void()> handler) const;

        /**
         * @brief 检查当前线程是否为运行时工作线程
         * @return 是返回 true
         */
        NEFORCE_NODISCARD bool running_in_this_thread() const noexcept { return get_worker_context() != nullptr; }

        /**
         * @brief 获取关联的事件循环
         * @return 事件循环指针
         */
        NEFORCE_NODISCARD reactor* context() const noexcept { return &owner_->reactor_; }

        /**
         * @brief 获取存活计数句柄
         * @return RAII 句柄
         */
        NEFORCE_NODISCARD work_handle acquire_work() const { return owner_->reactor_.get_executor().acquire_work(); }

        /**
         * @brief 相等比较
         * @param other 另一执行器
         * @return 同一运行时返回 true
         */
        NEFORCE_NODISCARD bool operator==(const executor& other) const noexcept { return owner_ == other.owner_; }

        /**
         * @brief 不等比较
         * @param other 另一执行器
         * @return 不相等返回 true
         */
        NEFORCE_NODISCARD bool operator!=(const executor& other) const noexcept { return !(*this == other); }

    private:
        runtime* owner_; ///< 运行时
    };

    /**
     * @brief 构造运行时
     */
    runtime();

    /**
     * @brief 构造运行时
     * @param opts 配置
     */
    explicit runtime(options opts);

    ~runtime();

    runtime(const runtime&) = delete;
    runtime& operator=(const runtime&) = delete;

    /**
     * @brief 获取运行时执行器
     * @return 执行器句柄
     */
    NEFORCE_NODISCARD any_executor get_executor() const;

    /**
     * @brief 获取事件循环
     * @return 事件循环引用
     */
    NEFORCE_NODISCARD reactor& get_reactor() noexcept { return reactor_; }

    /**
     * @brief 阻塞运行事件循环直到 stop()
     */
    void run();

    /**
     * @brief 停止事件循环与工作线程
     */
    void stop();

    /**
     * @brief 运行指定时长
     * @param d 时长
     * @return 到时返回 true
     */
    bool run_for(milliseconds d);

private:
    options opts_;                ///< 配置
    reactor reactor_;             ///< 事件循环
    thread_pool pool_;            ///< 工作线程池
    atomic<bool> stopped_{false}; ///< 停止标志
};

/**
 * @brief 获取进程级默认运行时
 * @return 默认运行时引用
 */
runtime& default_runtime();

/**
 * @brief 配置默认运行时
 * @param opts 配置
 * @note 必须在首次调用 default_runtime() 之前调用
 */
void configure_default_runtime(runtime::options opts);

/** @} */ // Runtime

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_EXECUTION_RUNTIME_HPP__
