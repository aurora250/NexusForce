#ifndef NEFORCE_CORE_ASYNC_COROUTINE_SELECT_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_SELECT_HPP__

/**
 * @file select.hpp
 * @brief 多路等待
 *
 * 把一个等待者节点同时注册到多个 channel 操作上，由一次 CAS 决定唯一赢家；
 * 输家直接从队列移除且不消费任何值。
 */

#include "NeForce/core/async/coroutine/channel.hpp"
#ifdef NEFORCE_STANDARD_20
#    include "NeForce/core/async/coroutine/timer.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @addtogroup Coroutine 协程
 * @{
 */

/**
 * @class select_result
 * @brief 多路等待结果
 * @tparam Awaiters 参与等待的操作类型
 */
template <typename... Awaiters>
class select_result {
private:
    static constexpr size_t npos = static_cast<size_t>(-1);

    size_t index_{npos};                                       ///< 赢家下标
    tuple<optional<typename Awaiters::value_type>...> values_; ///< 各操作结果

public:
    /**
     * @brief 设置赢家下标
     * @param index 下标
     */
    void set_index(const size_t index) noexcept { index_ = index; }

    /**
     * @brief 获取赢家下标
     * @return 赢家下标，被取消时返回 npos
     */
    NEFORCE_NODISCARD size_t index() const noexcept { return index_; }

    /**
     * @brief 检查是否被取消
     * @return 被取消返回 true
     */
    NEFORCE_NODISCARD bool cancelled() const noexcept { return index_ == npos; }

    /**
     * @brief 获取指定位置的结果存储
     * @tparam I 下标
     * @return 结果存储引用
     */
    template <size_t I>
    NEFORCE_NODISCARD auto& at() noexcept {
        return _NEFORCE get<I>(values_);
    }

    /**
     * @brief 取走指定位置的结果
     * @tparam I 下标
     * @return 操作结果
     */
    template <size_t I>
    NEFORCE_NODISCARD auto get() {
        return _NEFORCE move(*_NEFORCE get<I>(values_));
    }
};


/// @cond
NEFORCE_BEGIN_INNER__

/**
 * @struct select_control
 * @brief 多路等待的仲裁与唤醒
 */
struct select_control {
    atomic<int> winner_{-1};    ///< -1 未决，-2 已取消，其余为赢家下标
    coroutine_handle<> handle_; ///< 等待方协程
    atomic<int> phase_{0};      ///< 0 未挂起，1 已挂起，2 已唤醒，3 已放弃
    any_executor executor_;     ///< 等待方执行器

    /**
     * @brief 唤醒等待方
     */
    void wake() noexcept {
        int expected = 0;
        if (phase_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
            return;
        }
        expected = 1;
        if (phase_.compare_exchange_strong(expected, 2, memory_order_acq_rel) && handle_) {
            handle_.resume();
        }
    }
};

template <typename Awaiter, bool Read = Awaiter::is_read>
struct select_registration;

/**
 * @struct is_timer_selectable
 * @brief 判断等待器是否为定时器
 */
template <typename Awaiter>
struct is_timer_selectable : false_type {};

template <>
struct is_timer_selectable<sleep_awaiter> : true_type {};

/**
 * @struct timer_select_state
 * @brief 定时器参与 select 的仲裁状态
 */
struct timer_select_state {
    select_control* control_{nullptr}; ///< 仲裁控制
    size_t index_{0};                  ///< 定时器下标
    optional<unit>* slot_{nullptr};    ///< 结果槽
    atomic<bool> abandoned_{false};    ///< 是否已注销

    void fire() noexcept {
        if (abandoned_.load(memory_order_acquire) || control_ == nullptr || slot_ == nullptr) {
            return;
        }
        int expected = -1;
        if (!control_->winner_.compare_exchange_strong(expected, static_cast<int>(index_), memory_order_acq_rel)) {
            return;
        }
        slot_->emplace(unit{});
        control_->wake();
    }

    void abandon() noexcept { abandoned_.store(true, memory_order_release); }
};

/**
 * @struct select_registration
 * @brief 定时器的多路注册节点
 */
template <>
struct select_registration<sleep_awaiter, false> final {
    select_control* control_{nullptr};     ///< 仲裁控制
    size_t index_{0};                      ///< 下标
    optional<unit>* slot_{nullptr};        ///< 结果槽
    time_point<steady_clock> when_;        ///< 到期时间
    shared_ptr<timer_select_state> state_; ///< 定时器状态

    void start() {
        if (control_->winner_.load(memory_order_acquire) != -1) {
            return;
        }
        state_ = make_shared<timer_select_state>();
        state_->control_ = control_;
        state_->index_ = index_;
        state_->slot_ = slot_;
        const auto executor = control_->executor_;
        if (!executor || !executor.schedule_at(when_, [state = state_] { state->fire(); })) {
            state_->fire();
        }
    }

    void unregister() {
        if (state_) {
            state_->abandon();
        }
    }
};

/**
 * @struct select_registration
 * @brief 读操作的多路注册节点
 */
template <typename Awaiter>
struct select_registration<Awaiter, true> final : channel_read_node<typename Awaiter::element_type> {
    using element_type = typename Awaiter::element_type;
    using value_type = typename Awaiter::value_type;

    select_control* control_{nullptr};
    size_t index_{0};
    optional<value_type>* slot_{nullptr};
    Awaiter* awaiter_{nullptr};
    channel<element_type>* owner_{nullptr};
    bool queued_{false};
    bool claimed_{false};

    bool claim() noexcept override {
        if (claimed_) {
            return false;
        }
        int expected = -1;
        if (!control_->winner_.compare_exchange_strong(expected, static_cast<int>(index_), memory_order_acq_rel)) {
            return false;
        }
        claimed_ = true;
        return true;
    }

    NEFORCE_NODISCARD bool claimed() const noexcept override { return claimed_; }

    void set_value(element_type&& value) override {
        queued_ = false;
        slot_->emplace(value_type{_NEFORCE move(value)});
    }

    void set_error(const error_code ec) override {
        queued_ = false;
        slot_->emplace(value_type{unexpected(ec)});
    }

    void wake() noexcept override { control_->wake(); }

    void start() {
        if (control_->winner_.load(memory_order_acquire) != -1) {
            return;
        }
        if (!owner_->register_reader(this)) {
            queued_ = true;
        }
    }

    void unregister() {
        if (queued_) {
            owner_->remove_reader(this);
            queued_ = false;
        }
    }
};

/**
 * @struct select_registration
 * @brief 写操作的多路注册节点
 */
template <typename Awaiter>
struct select_registration<Awaiter, false> final : channel_write_node<typename Awaiter::element_type> {
    using element_type = typename Awaiter::element_type;
    using value_type = typename Awaiter::value_type;

    select_control* control_{nullptr};
    size_t index_{0};
    optional<value_type>* slot_{nullptr};
    Awaiter* awaiter_{nullptr};
    channel<element_type>* owner_{nullptr};
    bool queued_{false};
    bool claimed_{false};

    bool claim() noexcept override {
        if (claimed_) {
            return false;
        }
        int expected = -1;
        if (!control_->winner_.compare_exchange_strong(expected, static_cast<int>(index_), memory_order_acq_rel)) {
            return false;
        }
        claimed_ = true;
        return true;
    }

    NEFORCE_NODISCARD bool claimed() const noexcept override { return claimed_; }

    bool take_value(element_type& out) override {
        out = awaiter_->take_owned();
        return true;
    }

    void set_error(const error_code ec) override {
        queued_ = false;
        slot_->emplace(value_type{unexpected(ec)});
    }

    void wake() noexcept override {
        queued_ = false;
        if (!slot_->has_value()) {
            slot_->emplace(value_type{});
        }
        control_->wake();
    }

    void start() {
        if (control_->winner_.load(memory_order_acquire) != -1) {
            return;
        }
        if (!owner_->register_writer(this)) {
            queued_ = true;
        } else {
            claimed_ = true;
        }
    }

    void unregister() {
        if (queued_) {
            owner_->remove_writer(this);
            queued_ = false;
        }
    }
};

/**
 * @class select_awaiter
 * @brief 多路等待器
 * @tparam Awaiters 参与等待的操作类型
 */
template <typename... Awaiters>
class select_awaiter {
public:
    using result_type = select_result<Awaiters...>;

private:
    result_type& result_;
    tuple<Awaiters...> awaiters_;
    tuple<select_registration<Awaiters>...> registrations_;
    select_control control_;
    cancellation_slot slot_;

    template <size_t I>
    void init_registration() {
        auto& registration = _NEFORCE get<I>(registrations_);
        registration.control_ = &control_;
        registration.index_ = I;
        registration.slot_ = &result_.template at<I>();
        using awaiter_type = decay_t<decltype(_NEFORCE get<I>(awaiters_))>;
        if constexpr (is_timer_selectable<awaiter_type>::value) {
            registration.when_ = _NEFORCE get<I>(awaiters_).when();
        } else {
            registration.owner_ = _NEFORCE get<I>(awaiters_).owner();
            registration.awaiter_ = &_NEFORCE get<I>(awaiters_);
        }
    }

    template <size_t... Is>
    void init_registrations(index_sequence<Is...> /*unused*/) {
        (init_registration<Is>(), ...);
    }

    template <size_t... Is>
    void start_all(index_sequence<Is...> /*unused*/) {
        (_NEFORCE get<Is>(registrations_).start(), ...);
    }

    template <size_t... Is>
    void unregister_all(index_sequence<Is...> /*unused*/) {
        (_NEFORCE get<Is>(registrations_).unregister(), ...);
    }

    void cleanup() { unregister_all(index_sequence_for<Awaiters...>{}); }

public:
    /**
     * @brief 构造等待器
     * @param result 结果存储
     * @param awaiters 参与等待的操作
     */
    explicit select_awaiter(result_type& result, Awaiters... awaiters) :
    result_(result),
    awaiters_(_NEFORCE move(awaiters)...) {
        init_registrations(index_sequence_for<Awaiters...>{});
    }

    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> handle) {
        control_.handle_ = handle;
        control_.executor_ = handle.promise().get_executor();
        start_all(index_sequence_for<Awaiters...>{});
        if (control_.winner_.load(memory_order_acquire) != -1) {
            cleanup();
            return false;
        }
        slot_ = handle.promise().make_cancellation_slot();
        if (slot_.has_slot()) {
            if (slot_.is_cancelled()) {
                int expected = -1;
                static_cast<void>(control_.winner_.compare_exchange_strong(expected, -2));
                cleanup();
                return false;
            }
            slot_.assign([this] {
                int expected = -1;
                if (!control_.winner_.compare_exchange_strong(expected, -2, memory_order_acq_rel)) {
                    return;
                }
                cleanup();
                control_.wake();
            });
            if (control_.winner_.load(memory_order_acquire) != -1) {
                return false;
            }
        }
        int expected = 0;
        if (!control_.phase_.compare_exchange_strong(expected, 1, memory_order_acq_rel)) {
            cleanup();
            return false;
        }
        return true;
    }

    void await_resume() { cleanup(); }

    NEFORCE_NODISCARD int index() const noexcept { return control_.winner_.load(memory_order_acquire); }

    NEFORCE_NODISCARD result_type& result() noexcept { return result_; }
};

NEFORCE_END_INNER__
/// @endcond


/**
 * @brief 多路等待
 * @tparam Awaiters 参与等待的 channel 操作或定时器类型
 * @param awaiters 参与等待的操作
 * @return 赢家下标与对应结果
 */
template <typename... Awaiters>
task<select_result<Awaiters...>> select(Awaiters... awaiters) {
    static_assert(sizeof...(Awaiters) > 0, "select requires at least one operation");
    select_result<Awaiters...> result;
    inner::select_awaiter<Awaiters...> awaiter{result, _NEFORCE move(awaiters)...};
    co_await awaiter;
    const int winner = awaiter.index();
    if (winner >= 0) {
        result.set_index(static_cast<size_t>(winner));
    }
    co_return result;
}

/** @} */ // Coroutine

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_COROUTINE_SELECT_HPP__
