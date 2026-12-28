#ifndef NEFORCE_CORE_ASYNC_COROUTINE_CANCELLATION_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_CANCELLATION_HPP__

/**
 * @file cancellation.hpp
 * @brief 异步取消
 *
 * 取消由 cancellation_source 发起，经 cancellation_signal 分发给该信号创建的 cancellation_slot；
 * cancellation_state 把一个父 slot 与一个子 signal 绑在一起，使取消沿任务调用链自动向下传播。
 *
 * 取消是协作式的，挂起操作需要自行检查 slot 或注册回调，
 * 取消原因以 error_code 的形式记录在 result<T> 的错误位。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/exception/error_code.hpp"
#include "NeForce/core/exception/exception.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/weak_ptr.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/core/thread/thread.hpp"
#include "NeForce/core/utility/none.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup Cancellation 异步取消
 * @brief 异步操作取消支持
 * @{
 */

/**
 * @brief 构造取消错误码
 * @return 错误码为 errc::operation_canceled、类别为 generic 的错误码
 */
inline error_code make_cancellation_error() noexcept {
    return error_code(static_cast<int>(errc::operation_canceled), generic_category());
}

/**
 * @brief 构造操作已取消错误码
 * @return 错误码为 errc::operation_canceled、类别为 generic 的错误码
 */
inline error_code make_operation_aborted() noexcept { return make_cancellation_error(); }


class NEFORCE_API cancellation_slot;
class NEFORCE_API cancellation_signal;
class NEFORCE_API cancellation_source;


/**
 * @class cancellation_slot
 * @brief 取消槽
 *
 * 每个挂起操作可以持有一个槽；取消时槽上安装的回调被调用一次。
 * 槽是可拷贝的句柄，副本共享同一个回调。
 */
class NEFORCE_API cancellation_slot {
public:
    /// @brief 取消回调类型
    using cancel_handler = function<void()>;

private:
    struct cancellation_node;
    struct cancellation_core;

    shared_ptr<cancellation_core> core_; ///< 取消状态内核
    shared_ptr<cancellation_node> node_; ///< 槽节点

    friend class NEFORCE_API cancellation_signal;
    friend class NEFORCE_API cancellation_state;
    friend class NEFORCE_API cancellation_source;

    cancellation_slot(shared_ptr<cancellation_core> core, shared_ptr<cancellation_node> node);

    void detach() noexcept;

public:
    /**
     * @brief 构造空槽
     */
    cancellation_slot();

    /**
     * @brief 拷贝构造
     * @param other 源槽
     */
    cancellation_slot(const cancellation_slot& other);

    /**
     * @brief 移动构造
     * @param other 源槽
     */
    cancellation_slot(cancellation_slot&& other) noexcept;

    /**
     * @brief 拷贝赋值
     * @param other 源槽
     * @return 自身引用
     */
    cancellation_slot& operator=(const cancellation_slot& other);

    /**
     * @brief 移动赋值
     * @param other 源槽
     * @return 自身引用
     */
    cancellation_slot& operator=(cancellation_slot&& other) noexcept;

    /**
     * @brief 析构槽
     *
     * 最后一个副本销毁时注销回调，并等待正在执行的回调结束。
     */
    ~cancellation_slot();

    /**
     * @brief 从信号构造槽
     * @param signal 取消信号
     *
     * 等价于 signal.slot()。
     */
    explicit cancellation_slot(const cancellation_signal& signal);

    /**
     * @brief 检查是否已请求取消
     * @return 已取消返回 true
     */
    NEFORCE_NODISCARD bool is_cancelled() const noexcept;

    /**
     * @brief 获取取消原因
     * @return 已取消时返回取消原因，否则返回空错误码
     */
    NEFORCE_NODISCARD error_code reason() const;

    /**
     * @brief 安装取消回调
     * @param handler 取消时执行的回调
     * @return 安装成功返回 true；槽为空或已取消返回 false
     * @note 同一个槽只保留一个回调，重复安装为替换语义
     */
    bool assign(function<void()>&& handler);

    /**
     * @brief 注销已安装的回调
     * @note 若回调正在其他线程执行则等待其结束
     */
    void clear() noexcept;

    /**
     * @brief 检查是否绑定到取消状态
     * @return 已绑定返回 true
     */
    NEFORCE_NODISCARD bool has_slot() const noexcept;

    /**
     * @brief 检查两个槽是否引用同一个取消状态
     * @param other 另一个槽
     * @return 相同返回 true
     */
    NEFORCE_NODISCARD bool operator==(const cancellation_slot& other) const noexcept;

    /**
     * @brief 检查两个槽是否引用不同的取消状态
     * @param other 另一个槽
     * @return 不同返回 true
     */
    NEFORCE_NODISCARD bool operator!=(const cancellation_slot& other) const noexcept;
};

/**
 * @class cancellation_signal
 * @brief 取消信号
 *
 * 取消的发射点；每次 slot() 产生一个新的取消槽，多个槽互相独立。
 */
class NEFORCE_API cancellation_signal {
private:
    using cancellation_core = cancellation_slot::cancellation_core;
    using cancellation_node = cancellation_slot::cancellation_node;

    shared_ptr<cancellation_core> core_; ///< 取消状态内核

    friend class cancellation_source;

    explicit cancellation_signal(shared_ptr<cancellation_core> core);

public:
    /**
     * @brief 构造空信号
     */
    cancellation_signal();

    /**
     * @brief 创建一个取消槽
     * @return 绑定到本信号的新槽
     */
    NEFORCE_NODISCARD cancellation_slot slot() const;

    /**
     * @brief 发布取消
     * @param reason 取消原因
     *
     * @note 只有首次发布生效，重复发布被忽略
     */
    void emit(error_code reason = make_cancellation_error()) const;

    /**
     * @brief 检查是否已取消
     * @return 已取消返回 true
     */
    NEFORCE_NODISCARD bool is_cancelled() const noexcept;

    /**
     * @brief 获取取消原因
     * @return 已取消时返回取消原因，否则返回空错误码
     */
    NEFORCE_NODISCARD error_code reason() const;

    /**
     * @brief 检查信号是否有效
     * @return 有效返回 true
     */
    explicit operator bool() const noexcept;
};

/**
 * @class cancellation_source
 * @brief 取消源
 *
 * 取消的拥有者，可以被多个 signal 共享；首次 cancel() 生效。
 */
class NEFORCE_API cancellation_source {
private:
    using cancellation_core = cancellation_slot::cancellation_core;
    using cancellation_node = cancellation_slot::cancellation_node;

    shared_ptr<cancellation_core> core_; ///< 取消状态内核

    friend class cancellation_state;

public:
    /**
     * @brief 构造可取消的源
     */
    cancellation_source();

    /**
     * @brief 构造不可取消的源
     */
    explicit cancellation_source(none_t /*none*/) noexcept;

    /**
     * @brief 创建一个取消信号
     * @return 绑定到本源的新信号
     */
    NEFORCE_NODISCARD cancellation_signal signal() const;

    /**
     * @brief 请求取消
     * @param reason 取消原因
     *
     * @note 只有首次取消生效，重复取消被忽略
     */
    void cancel(error_code reason = make_cancellation_error()) const;

    /**
     * @brief 检查是否已取消
     * @return 已取消返回 true
     */
    NEFORCE_NODISCARD bool is_cancelled() const noexcept;

    /**
     * @brief 检查是否具备取消能力
     * @return 具备返回 true
     */
    NEFORCE_NODISCARD bool stop_possible() const noexcept;

    /**
     * @brief 获取取消原因
     * @return 已取消时返回取消原因，否则返回空错误码
     */
    NEFORCE_NODISCARD error_code reason() const;

    /**
     * @brief 检查源是否有效
     * @return 有效返回 true
     */
    explicit operator bool() const noexcept;

    /**
     * @brief 检查两个源是否共享取消状态
     * @param other 另一个源
     * @return 共享返回 true
     */
    NEFORCE_NODISCARD bool operator==(const cancellation_source& other) const noexcept { return core_ == other.core_; }

    /**
     * @brief 检查两个源是否不共享取消状态
     * @param other 另一个源
     * @return 不共享返回 true
     */
    NEFORCE_NODISCARD bool operator!=(const cancellation_source& other) const noexcept { return !(*this == other); }
};

/**
 * @class cancellation_state
 * @brief 绑定到任务的取消状态
 *
 * 持有父任务的取消槽与本任务自己的取消源，
 * 父槽取消时向子源转发，由本任务等待的子任务通过 signal() 获得槽并继承取消。
 */
class NEFORCE_API cancellation_state {
private:
    cancellation_slot parent_;   ///< 父任务取消槽
    cancellation_source source_; ///< 本任务取消源

public:
    cancellation_state() = default;

    cancellation_state(const cancellation_state&) = delete;
    cancellation_state& operator=(const cancellation_state&) = delete;

    /**
     * @brief 绑定父取消槽
     * @param slot 父任务的取消槽
     * @note 绑定后父槽取消会转发到本状态的源，已取消的父槽会立即转发
     */
    void bind(cancellation_slot slot);

    /**
     * @brief 获取父取消槽
     * @return 父任务的取消槽
     */
    NEFORCE_NODISCARD cancellation_slot slot() const noexcept { return parent_; }

    /**
     * @brief 获取本任务的取消信号
     * @return 供子任务继承的取消信号
     */
    NEFORCE_NODISCARD cancellation_signal signal() const { return source_.signal(); }

    /**
     * @brief 获取本任务的取消源
     * @return 取消源引用
     */
    NEFORCE_NODISCARD cancellation_source& source() noexcept { return source_; }

    /**
     * @brief 检查是否已取消
     * @return 已取消返回 true
     */
    NEFORCE_NODISCARD bool is_cancelled() const noexcept { return parent_.is_cancelled() || source_.is_cancelled(); }

    /**
     * @brief 获取取消原因
     * @return 已取消时返回取消原因，否则返回空错误码
     */
    NEFORCE_NODISCARD error_code reason() const { return parent_.is_cancelled() ? parent_.reason() : source_.reason(); }
};

/** @} */ // Cancellation

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_CANCELLATION_HPP__
