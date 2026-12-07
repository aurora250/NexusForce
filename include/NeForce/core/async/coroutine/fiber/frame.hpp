#ifndef NEFORCE_CORE_ASYNC_COROUTINE_FRAME_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_FRAME_HPP__

/**
 * @file frame.hpp
 * @brief 有栈协程的公共帧、上下文与句柄
 */

#include "NeForce/core/async/coroutine/cancellation.hpp"
#include "NeForce/core/async/coroutine/fiber/config.hpp"
#include "NeForce/core/async/execution/any_executor.hpp"
#include "NeForce/core/async/execution/work_guard.hpp"
#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/exception/exception_ptr.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

/**
 * @addtogroup Coroutine 协程
 * @{
 */

struct frame;
struct frame_state;


/**
 * @enum frame_status
 * @brief 帧状态
 */
enum class frame_status : uint32_t {
    created = 0,    ///< 已创建
    running = 1,    ///< 正在执行
    suspending = 2, ///< 正在挂起
    suspended = 3,  ///< 已挂起
    ready = 4,      ///< 子操作已同步完成
    completed = 5,  ///< 正常完成
    cancelled = 6,  ///< 已取消
    failed = 7      ///< 因异常结束
};

/**
 * @brief 判断状态是否为终态
 * @param status 帧状态
 * @return 终态返回 true
 */
NEFORCE_NODISCARD inline bool is_terminal(const frame_status status) noexcept {
    return status == frame_status::completed || status == frame_status::cancelled || status == frame_status::failed;
}


/**
 * @struct frame_ops
 * @brief 帧操作表
 */
struct frame_ops {
    void (*resume)(frame*);          ///< 推进到下一个挂起点或完成
    void (*destroy)(frame*);         ///< 按精确类型销毁帧
    void (*request_cancel)(frame*);  ///< 请求取消
    bool (*done)(const frame*);      ///< 是否为终态
    void (*take)(frame*, void* out); ///< 把结果移入 out
};


/**
 * @class handle
 * @brief 类型擦除的帧句柄
 */
class handle {
public:
    handle() noexcept = default;

    /**
     * @brief 从帧构造句柄
     * @param f 帧指针
     */
    explicit handle(frame* f) noexcept :
    frame_(f) {}

    /**
     * @brief 检查句柄是否有效
     * @return 有效返回 true
     */
    explicit operator bool() const noexcept { return frame_ != nullptr; }

    /**
     * @brief 获取帧指针
     * @return 帧指针，空句柄返回 nullptr
     */
    NEFORCE_NODISCARD frame* frame_ptr() const noexcept { return frame_; }

    /**
     * @brief 恢复帧
     * @note 只能在拥有该帧的线程调用
     */
    void resume() const noexcept;

    /**
     * @brief 销毁帧
     * @note 只能用于未启动或已完成的帧
     */
    void destroy() const noexcept;

    /**
     * @brief 请求取消
     */
    void request_cancel() const noexcept;

    /**
     * @brief 检查帧是否完成
     * @return 完成返回 true
     */
    NEFORCE_NODISCARD bool done() const noexcept;

    /**
     * @brief 获取帧地址
     * @return 稳定的帧地址
     */
    NEFORCE_NODISCARD void* address() const noexcept;

    /**
     * @brief 获取帧上下文
     * @return 帧上下文引用
     */
    NEFORCE_NODISCARD frame_state& context() const noexcept;

    /**
     * @brief 从地址构造句柄
     * @param address 帧地址
     * @return 句柄
     */
    NEFORCE_NODISCARD static handle from_address(void* address) noexcept {
        return handle(static_cast<frame*>(address));
    }

private:
    frame* frame_{nullptr}; ///< 目标帧
};


/**
 * @struct frame_state
 * @brief 每协程共享上下文
 */
struct frame_state {
    frame_state() noexcept :
    status(static_cast<uint32_t>(frame_status::created)),
    has_waiter(false) {}

    atomic<uint32_t> status;   ///< frame_status 的原子形式
    any_executor executor;     ///< 恢复执行器
    cancellation_state cancel; ///< 取消上下文
    handle continuation;       ///< 完成后要恢复的父帧
    exception_ptr exception;   ///< 未处理异常
    work_handle keep_alive;    ///< 执行器保活句柄
    mutex m;                   ///< 保护续体、完成发布与收尾判定
    condition_variable cv;     ///< 阻塞边界等待完成位
    bool has_waiter;           ///< 是否存在阻塞等待者
};

/**
 * @struct frame
 * @brief 协程帧基类
 */
struct frame {
    /**
     * @brief 构造帧
     * @param table 操作表
     */
    explicit frame(const frame_ops* table) noexcept :
    ops(table) {}

    const frame_ops* ops{nullptr}; ///< 操作表
    frame_state state;             ///< 共享上下文
    frame* next_ready{nullptr};    ///< 就绪链链接
    uint32_t flags{0};             ///< 帧标志
};


/**
 * @enum frame_flags
 * @brief 帧标志位
 */
enum frame_flags : uint32_t {
    frame_detached = 1U << 0,            ///< 所有权已交给完成回收器
    frame_destroy_on_complete = 1U << 1, ///< 完成时销毁
    frame_cancel_requested = 1U << 2,    ///< 已请求取消
    frame_started = 1U << 3              ///< 已启动
};

inline void handle::resume() const noexcept {
    if (frame_ != nullptr && frame_->ops != nullptr) {
        frame_->ops->resume(frame_);
    }
}

inline void handle::destroy() const noexcept {
    if (frame_ != nullptr && frame_->ops != nullptr) {
        frame_->ops->destroy(frame_);
    }
}

inline void handle::request_cancel() const noexcept {
    if (frame_ != nullptr && frame_->ops != nullptr) {
        frame_->ops->request_cancel(frame_);
    }
}

inline bool handle::done() const noexcept {
    return frame_ == nullptr || frame_->ops == nullptr || frame_->ops->done(frame_);
}

inline void* handle::address() const noexcept { return frame_; }

inline frame_state& handle::context() const noexcept { return frame_->state; }

NEFORCE_BEGIN_INNER__
NEFORCE_API void enqueue_ready(frame* f) noexcept;
NEFORCE_API frame* dequeue_ready() noexcept;
NEFORCE_NODISCARD NEFORCE_API bool is_draining() noexcept;
NEFORCE_API void set_draining(bool value) noexcept;
NEFORCE_NODISCARD NEFORCE_API bool has_ready() noexcept;
NEFORCE_API void resume_waiter(handle parent) noexcept;
NEFORCE_API void notify_parent(frame* child) noexcept;
NEFORCE_END_INNER__

/**
 * @brief 驱动就绪链
 * @param root 首个要恢复的帧
 */
NEFORCE_API void resume_chain(handle root) noexcept;

/**
 * @brief 驱动当前线程的就绪链
 */
NEFORCE_API void resume_ready() noexcept;

/** @} */ // Coroutine

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_FRAME_HPP__
