#ifndef NEFORCE_CORE_ASYNC_EXECUTION_ANY_EXECUTOR_HPP__
#define NEFORCE_CORE_ASYNC_EXECUTION_ANY_EXECUTOR_HPP__

/**
 * @file any_executor.hpp
 * @brief 类型擦除执行器
 *
 * 提供 execute、schedule_at、存活计数与上下文查询。
 */

#include "NeForce/core/async/execution/executor.hpp"
#include "NeForce/core/async/execution/work_guard.hpp"
#include "NeForce/core/memory/construct.hpp"
#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

class reactor;

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup Executor 执行器
 * @brief 多态执行器抽象
 * @{
 */

/**
 * @class any_executor
 * @brief 类型擦除执行器
 *
 * @note 所引用的执行上下文生命周期必须长于执行器。
 * @note execute 与 schedule_at 返回 false 表示当前不接受该工作，调用方必须处理。
 */
class any_executor {
public:
    /// @brief 内联存储容量
    static constexpr size_t storage_size = 2 * sizeof(void*);

    /**
     * @brief 构造空执行器
     */
    any_executor() noexcept = default;

    /**
     * @brief 从具体执行器构造
     * @tparam E 执行器类型
     * @param exec 执行器对象
     */
    template <typename E, enable_if_t<!is_same_v<decay_t<E>, any_executor> && is_executor_v<E> &&
                                              sizeof(E) <= storage_size && alignof(E) <= alignof(void*),
                                      int> = 0>
    any_executor(E exec) {
        construct(reinterpret_cast<E*>(storage_.data), _NEFORCE move(exec));
        vt_ = table_for<E>();
    }

    /**
     * @brief 拷贝构造
     * @param other 源执行器
     */
    any_executor(const any_executor& other) :
    vt_(other.vt_) {
        if (vt_ != nullptr) {
            vt_->copy(storage_.data, other.storage_.data);
        }
    }

    /**
     * @brief 移动构造
     * @param other 源执行器
     */
    any_executor(any_executor&& other) noexcept :
    vt_(other.vt_) {
        if (vt_ != nullptr) {
            vt_->move(storage_.data, other.storage_.data);
            other.vt_ = nullptr;
        }
    }

    /**
     * @brief 拷贝赋值
     * @param other 源执行器
     * @return 自身引用
     */
    any_executor& operator=(const any_executor& other) {
        if (this != &other) {
            reset();
            vt_ = other.vt_;
            if (vt_ != nullptr) {
                vt_->copy(storage_.data, other.storage_.data);
            }
        }
        return *this;
    }

    /**
     * @brief 移动赋值
     * @param other 源执行器
     * @return 自身引用
     */
    any_executor& operator=(any_executor&& other) noexcept {
        if (this != &other) {
            reset();
            vt_ = other.vt_;
            if (vt_ != nullptr) {
                vt_->move(storage_.data, other.storage_.data);
                other.vt_ = nullptr;
            }
        }
        return *this;
    }

    ~any_executor() { reset(); }

    /**
     * @brief 投递 handler
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    bool execute(function<void()> handler) const {
        return vt_ != nullptr &&
               vt_->execute(const_cast<void*>(static_cast<const void*>(storage_.data)), move(handler));
    }

    /**
     * @brief 在指定时间点投递 handler
     * @param when 绝对时间点
     * @param handler 要执行的回调
     * @return 接受返回 true；执行器不支持定时返回 false
     */
    bool schedule_at(time_point<steady_clock> when, function<void()> handler) const {
        return vt_ != nullptr &&
               vt_->schedule_at(const_cast<void*>(static_cast<const void*>(storage_.data)), when, move(handler));
    }

    /**
     * @brief 检查当前线程是否在该执行器上下文中
     * @return 是返回 true
     */
    bool running_in_this_thread() const noexcept {
        return vt_ != nullptr && vt_->running_in_this_thread(static_cast<const void*>(storage_.data));
    }

    /**
     * @brief 获取关联的事件循环
     * @return 事件循环指针；非事件循环执行器返回 nullptr
     */
    NEFORCE_NODISCARD reactor* context() const noexcept {
        return vt_ != nullptr ? vt_->context(static_cast<const void*>(storage_.data)) : nullptr;
    }

    /**
     * @brief 获取存活计数句柄
     * @return RAII 句柄，析构时递减计数
     */
    NEFORCE_NODISCARD work_handle acquire_work() const {
        return vt_ != nullptr ? vt_->acquire_work(const_cast<void*>(static_cast<const void*>(storage_.data)))
                              : work_handle{};
    }

    /**
     * @brief 检查执行器是否有效
     * @return 有效返回 true
     */
    explicit operator bool() const noexcept { return vt_ != nullptr; }

    /**
     * @brief 相等比较
     * @param lhs 左操作数
     * @param rhs 右操作数
     * @return 相同类型且底层相等返回 true
     */
    friend bool operator==(const any_executor& lhs, const any_executor& rhs) noexcept {
        if (lhs.vt_ != rhs.vt_) {
            return false;
        }
        if (lhs.vt_ == nullptr) {
            return true;
        }
        return lhs.vt_->equal(lhs.storage_.data, rhs.storage_.data);
    }

    /**
     * @brief 不等比较
     * @param lhs 左操作数
     * @param rhs 右操作数
     * @return 不相等返回 true
     */
    friend bool operator!=(const any_executor& lhs, const any_executor& rhs) noexcept { return !(lhs == rhs); }

private:
    struct vtable {
        bool (*execute)(void*, function<void()>);
        bool (*schedule_at)(void*, time_point<steady_clock>, function<void()>);
        bool (*running_in_this_thread)(const void*) noexcept;
        reactor* (*context)(const void*) noexcept;
        work_handle (*acquire_work)(void*);
        void (*copy)(void*, const void*);
        void (*move)(void*, void*);
        void (*destroy)(void*) noexcept;
        bool (*equal)(const void*, const void*) noexcept;
    };

    struct storage_t {
        alignas(void*) byte_t data[storage_size]{};
    };

    template <typename E>
    static bool call_execute(void* object, function<void()> handler) {
        return execute_impl(*static_cast<E*>(object), move(handler), 0);
    }

    template <typename E>
    static auto execute_impl(E& exec, function<void()> handler, int /*unused*/)
            -> enable_if_t<!is_void_v<decltype(exec.execute(move(handler)))>, bool> {
        return static_cast<bool>(exec.execute(move(handler)));
    }

    template <typename E>
    static auto execute_impl(E& exec, function<void()> handler, long /*unused*/)
            -> enable_if_t<is_void_v<decltype(exec.execute(move(handler)))>, bool> {
        exec.execute(move(handler));
        return true;
    }

    template <typename E>
    static bool call_schedule_at(void* object, time_point<steady_clock> when, function<void()> handler) {
        return schedule_at_impl(*static_cast<E*>(object), when, move(handler), 0);
    }

    template <typename E>
    static auto schedule_at_impl(E& exec, time_point<steady_clock> when, function<void()> handler, int /*unused*/)
            -> decltype(static_cast<bool>(exec.schedule_at(when, move(handler)))) {
        return static_cast<bool>(exec.schedule_at(when, move(handler)));
    }

    template <typename E>
    static bool schedule_at_impl(E& /*unused*/, time_point<steady_clock> /*unused*/, function<void()> /*unused*/,
                                 long /*unused*/) {
        return false;
    }

    template <typename E>
    static bool call_running(const void* object) noexcept {
        return running_impl(*static_cast<const E*>(object), 0);
    }

    template <typename E>
    static auto running_impl(const E& exec, int /*unused*/)
            -> decltype(static_cast<bool>(exec.running_in_this_thread())) {
        return static_cast<bool>(exec.running_in_this_thread());
    }

    template <typename E>
    static bool running_impl(const E& /*unused*/, long /*unused*/) {
        return false;
    }

    template <typename E, typename = void>
    struct has_context : false_type {};

    template <typename E>
    struct has_context<E, void_t<decltype(declval<const E&>().context())>> : true_type {};

    static reactor* context_ptr(reactor& ctx) noexcept { return &ctx; }
    static reactor* context_ptr(reactor* ctx) noexcept { return ctx; }

    template <typename E>
    static reactor* call_context(const void* object) noexcept {
        return context_impl(*static_cast<const E*>(object), has_context<E>{});
    }

    template <typename E>
    static reactor* context_impl(const E& exec, true_type /*unused*/) noexcept {
        return context_ptr(exec.context());
    }

    template <typename E>
    static reactor* context_impl(const E& /*unused*/, false_type /*unused*/) noexcept {
        return nullptr;
    }

    template <typename E>
    static work_handle call_work(void* object) {
        return work_impl(*static_cast<E*>(object), 0);
    }

    template <typename E>
    static auto work_impl(E& exec, int /*unused*/) -> decltype(exec.acquire_work()) {
        return exec.acquire_work();
    }

    template <typename E>
    static work_handle work_impl(E& /*unused*/, long /*unused*/) {
        return {};
    }

    template <typename E>
    static void call_copy(void* dst, const void* src) {
        construct(static_cast<E*>(dst), *static_cast<const E*>(src));
    }

    template <typename E>
    static void call_move(void* dst, void* src) {
        construct(static_cast<E*>(dst), _NEFORCE move(*static_cast<E*>(src)));
        destroy(static_cast<E*>(src));
    }

    template <typename E>
    static void call_destroy(void* object) noexcept {
        destroy(static_cast<E*>(object));
    }

    template <typename E>
    static bool call_equal(const void* lhs, const void* rhs) noexcept {
        return equal_impl(*static_cast<const E*>(lhs), *static_cast<const E*>(rhs), 0);
    }

    template <typename E>
    static auto equal_impl(const E& lhs, const E& rhs, int /*unused*/) -> decltype(static_cast<bool>(lhs == rhs)) {
        return static_cast<bool>(lhs == rhs);
    }

    template <typename E>
    static bool equal_impl(const E& /*unused*/, const E& /*unused*/, long /*unused*/) noexcept {
        return true;
    }

    template <typename E>
    static const vtable* table_for() {
        static const vtable table = {&call_execute<E>, &call_schedule_at<E>, &call_running<E>,
                                     &call_context<E>, &call_work<E>,        &call_copy<E>,
                                     &call_move<E>,    &call_destroy<E>,     &call_equal<E>};
        return &table;
    }

    void reset() noexcept {
        if (vt_ != nullptr) {
            vt_->destroy(storage_.data);
            vt_ = nullptr;
        }
    }

    const vtable* vt_{nullptr};   ///< vtable
    mutable storage_t storage_{}; ///< 内联存储
};

/** @} */ // Executor

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_EXECUTION_ANY_EXECUTOR_HPP__
