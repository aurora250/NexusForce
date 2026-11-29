#ifndef NEFORCE_CORE_ASYNC_COROUTINE_CHANNEL_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_CHANNEL_HPP__

/**
 * @file channel.hpp
 * @brief CSP 有缓冲消息通道
 *
 * 线程安全的有限容量消息通道：阻塞读写与协程读写共存，
 * 协程等待者可被取消，并可注册到 select 做多路等待。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/container/deque.hpp"
#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/exception/error_code.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/core/utility/optional.hpp"
#ifdef NEFORCE_STANDARD_20
#    include "NeForce/core/async/coroutine/task.hpp"
#endif
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup Channel 消息通道
 * @brief CSP 有缓冲消息通道
 * @{
 */

template <typename T>
class channel;

/// @cond
NEFORCE_BEGIN_INNER__

/**
 * @struct channel_read_node
 * @brief 读等待者节点
 *
 * 投递前必须先 claim 成功；claim 使用 CAS，保证取消、投递与多路选择只有一个赢家。
 */
template <typename T>
struct channel_read_node {
    virtual ~channel_read_node() = default;

    virtual bool claim() noexcept = 0;

    NEFORCE_NODISCARD virtual bool claimed() const noexcept = 0;

    virtual void set_value(T&& value) = 0;

    virtual void set_error(error_code ec) = 0;

    virtual void wake() noexcept = 0;
};

/**
 * @struct channel_write_node
 * @brief 写等待者节点
 */
template <typename T>
struct channel_write_node {
    virtual ~channel_write_node() = default;

    virtual bool claim() noexcept = 0;

    NEFORCE_NODISCARD virtual bool claimed() const noexcept = 0;

    virtual bool take_value(T& out) = 0;

    virtual void set_error(error_code ec) = 0;

    virtual void wake() noexcept = 0;
};

NEFORCE_END_INNER__
/// @endcond

/**
 * @class channel
 * @brief 有限容量的 CSP 消息通道
 * @tparam T 消息类型
 *
 * 容量为 0 表示无缓冲（同步握手），capacity_max 表示无上限。
 * 关闭后新操作返回 broken_pipe，已挂起的等待者以 operation_canceled 唤醒。
 */
template <typename T>
class channel {
public:
    /**
     * @brief 最大容量常量
     */
    static constexpr size_t capacity_max = numeric_traits<size_t>::max();

private:
    size_t capacity_;
    deque<T> queue_;
    atomic<size_t> size_{0};
    atomic<bool> closed_{false};
    optional<T> handoff_;
    deque<inner::channel_read_node<T>*> readers_;
    deque<inner::channel_write_node<T>*> writers_;
    mutable mutex control_mutex_;
    condition_variable not_empty_;
    condition_variable not_full_;

    bool take_ready_locked(optional<T>& value, error_code& error, inner::channel_write_node<T>*& wake_writer) {
        wake_writer = nullptr;
        if (capacity_ == 0) {
            if (handoff_.has_value()) {
                value.emplace(_NEFORCE move(*handoff_));
                handoff_.reset();
                size_.store(0, memory_order_release);
                not_full_.notify_all();
                return true;
            }
            while (!writers_.empty()) {
                auto* node = writers_.front();
                writers_.pop_front();
                if (!node->claim()) {
                    continue;
                }
                T taken;
                if (!node->take_value(taken)) {
                    continue;
                }
                value.emplace(_NEFORCE move(taken));
                wake_writer = node;
                return true;
            }
            if (closed_.load(memory_order_acquire)) {
                error = make_error_code(errc::broken_pipe);
                return true;
            }
            return false;
        }
        if (!queue_.empty()) {
            value.emplace(_NEFORCE move(queue_.front()));
            queue_.pop_front();
            size_.fetch_sub(1, memory_order_relaxed);
            refill_buffer_locked(wake_writer);
            if (wake_writer == nullptr) {
                not_full_.notify_one();
            }
            return true;
        }
        if (closed_.load(memory_order_acquire)) {
            error = make_error_code(errc::broken_pipe);
            return true;
        }
        return false;
    }

    void refill_buffer_locked(inner::channel_write_node<T>*& wake_writer) {
        wake_writer = nullptr;
        if (capacity_ == 0 || size_.load(memory_order_relaxed) >= capacity_) {
            return;
        }
        while (!writers_.empty()) {
            auto* node = writers_.front();
            writers_.pop_front();
            if (!node->claim()) {
                continue;
            }
            T value;
            if (!node->take_value(value)) {
                continue;
            }
            queue_.push_back(_NEFORCE move(value));
            size_.fetch_add(1, memory_order_relaxed);
            wake_writer = node;
            return;
        }
    }

    bool deliver_locked(T&& value, inner::channel_read_node<T>*& wake_reader) {
        wake_reader = nullptr;
        while (!readers_.empty()) {
            auto* node = readers_.front();
            readers_.pop_front();
            if (!node->claim()) {
                continue;
            }
            node->set_value(_NEFORCE move(value));
            wake_reader = node;
            return true;
        }
        return false;
    }

    bool try_start_write_locked(inner::channel_write_node<T>& node) {
        if (closed_.load(memory_order_acquire)) {
            if (node.claim()) {
                node.set_error(make_error_code(errc::broken_pipe));
            }
            return true;
        }
        if (capacity_ == 0) {
            if (readers_.empty()) {
                return false;
            }
            T value;
            if (!node.take_value(value)) {
                return true;
            }
            inner::channel_read_node<T>* wake_reader{nullptr};
            if (deliver_locked(_NEFORCE move(value), wake_reader)) {
                if (wake_reader != nullptr) {
                    wake_reader->wake();
                }
                return true;
            }
            return false;
        }
        if (size_.load(memory_order_relaxed) >= capacity_) {
            return false;
        }
        T value;
        if (!node.take_value(value)) {
            return true;
        }
        inner::channel_read_node<T>* wake_reader{nullptr};
        if (deliver_locked(_NEFORCE move(value), wake_reader)) {
            if (wake_reader != nullptr) {
                wake_reader->wake();
            }
            return true;
        }
        queue_.push_back(_NEFORCE move(value));
        size_.fetch_add(1, memory_order_relaxed);
        not_empty_.notify_one();
        return true;
    }

    void take_back_locked(T&& value) {
        if (capacity_ == 0) {
            if (!handoff_.has_value()) {
                handoff_.emplace(_NEFORCE move(value));
                size_.store(1, memory_order_release);
                not_empty_.notify_all();
            }
            return;
        }
        queue_.push_front(_NEFORCE move(value));
        size_.fetch_add(1, memory_order_relaxed);
        not_empty_.notify_one();
    }

public:
#ifdef NEFORCE_STANDARD_20
    /**
     * @class read_awaiter
     * @brief 协程读等待器
     */
    class read_awaiter final : public inner::channel_read_node<T> {
    private:
        channel* owner_{nullptr};
        optional<T> value_;
        error_code error_{};
        coroutine_handle<> handle_{nullptr};
        atomic<int> state_{0}; ///< 0 等待，1 已投递，2 已取消
        cancellation_slot slot_;
        bool armed_{false};

    public:
        using element_type = T;
        using value_type = result<T>;
        static constexpr bool is_read = true;

        explicit read_awaiter(channel& owner) :
        owner_(&owner) {}

        NEFORCE_NODISCARD channel* owner() const noexcept { return owner_; }

        bool claim() noexcept override {
            int expected = 0;
            return state_.compare_exchange_strong(expected, 1, memory_order_acq_rel);
        }

        NEFORCE_NODISCARD bool claimed() const noexcept override { return state_.load(memory_order_acquire) != 0; }

        void set_value(T&& value) override { value_.emplace(_NEFORCE move(value)); }

        void set_error(const error_code ec) override { error_ = ec; }

        void wake() noexcept override {
            if (handle_) {
                handle_.resume();
            }
        }

        void cancel() noexcept {
            int expected = 0;
            if (!state_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
                return;
            }
            owner_->remove_reader(this);
            if (armed_ && handle_) {
                handle_.resume();
            }
        }

        NEFORCE_NODISCARD bool await_ready() {
            unique_lock<mutex> lock{owner_->control_mutex_};
            inner::channel_write_node<T>* wake_writer{nullptr};
            const bool ready = owner_->take_ready_locked(value_, error_, wake_writer);
            lock.unlock_quiet();
            if (wake_writer != nullptr) {
                wake_writer->wake();
            }
            return ready;
        }

        template <typename Promise>
        bool await_suspend(coroutine_handle<Promise> handle) {
            handle_ = handle;
            {
                unique_lock<mutex> lock{owner_->control_mutex_};
                inner::channel_write_node<T>* wake_writer{nullptr};
                if (owner_->take_ready_locked(value_, error_, wake_writer)) {
                    lock.unlock_quiet();
                    if (wake_writer != nullptr) {
                        wake_writer->wake();
                    }
                    return false;
                }
                owner_->readers_.push_back(this);
            }
            slot_ = handle.promise().make_cancellation_slot();
            if (slot_.has_slot()) {
                if (slot_.is_cancelled()) {
                    int expected = 0;
                    if (state_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
                        owner_->remove_reader(this);
                    }
                    return false;
                }
                slot_.assign([this] { cancel(); });
                if (state_.load(memory_order_acquire) == 2) {
                    return false;
                }
            }
            armed_ = true;
            return true;
        }

        result<T> await_resume() {
            if (state_.load(memory_order_acquire) == 2) {
                return unexpected(error_code(static_cast<int>(errc::operation_canceled), generic_category()));
            }
            if (error_) {
                return unexpected(error_);
            }
            if (!value_.has_value()) {
                return unexpected(error_code(static_cast<int>(errc::operation_canceled), generic_category()));
            }
            return _NEFORCE move(*value_);
        }
    };

    /**
     * @class write_awaiter
     * @brief 协程写等待器
     */
    class write_awaiter final : public inner::channel_write_node<T> {
    private:
        channel* owner_{nullptr};
        optional<T> value_;
        error_code error_{};
        coroutine_handle<> handle_{nullptr};
        atomic<int> state_{0};
        cancellation_slot slot_;
        bool armed_{false};

    public:
        using element_type = T;
        using value_type = result<void>;
        static constexpr bool is_read = false;

        write_awaiter(channel& owner, T value) :
        owner_(&owner),
        value_(_NEFORCE move(value)) {}

        NEFORCE_NODISCARD channel* owner() const noexcept { return owner_; }

        NEFORCE_NODISCARD T take_owned() {
            T out = _NEFORCE move(*value_);
            value_.reset();
            return out;
        }

        bool claim() noexcept override {
            int expected = 0;
            return state_.compare_exchange_strong(expected, 1, memory_order_acq_rel);
        }

        NEFORCE_NODISCARD bool claimed() const noexcept override { return state_.load(memory_order_acquire) != 0; }

        bool take_value(T& out) override {
            if (!value_.has_value()) {
                return false;
            }
            out = _NEFORCE move(*value_);
            value_.reset();
            return true;
        }

        void set_error(const error_code ec) override { error_ = ec; }

        void wake() noexcept override {
            if (handle_) {
                handle_.resume();
            }
        }

        void cancel() noexcept {
            int expected = 0;
            if (!state_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
                return;
            }
            owner_->remove_writer(this);
            if (armed_ && handle_) {
                handle_.resume();
            }
        }

        NEFORCE_NODISCARD bool await_ready() {
            unique_lock<mutex> lock{owner_->control_mutex_};
            return owner_->try_start_write_locked(*this);
        }

        template <typename Promise>
        bool await_suspend(coroutine_handle<Promise> handle) {
            handle_ = handle;
            {
                unique_lock<mutex> lock{owner_->control_mutex_};
                if (owner_->try_start_write_locked(*this)) {
                    return false;
                }
                owner_->writers_.push_back(this);
                owner_->not_empty_.notify_all();
            }
            slot_ = handle.promise().make_cancellation_slot();
            if (slot_.has_slot()) {
                if (slot_.is_cancelled()) {
                    int expected = 0;
                    if (state_.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
                        owner_->remove_writer(this);
                    }
                    return false;
                }
                slot_.assign([this] { cancel(); });
                if (state_.load(memory_order_acquire) == 2) {
                    return false;
                }
            }
            armed_ = true;
            return true;
        }

        result<void> await_resume() {
            if (state_.load(memory_order_acquire) == 2) {
                return unexpected(error_code(static_cast<int>(errc::operation_canceled), generic_category()));
            }
            if (error_) {
                return unexpected(error_);
            }
            return {};
        }
    };
#endif

    /**
     * @brief 构造函数
     * @param capacity 通道容量，0 表示无缓冲，capacity_max 表示无上限
     */
    explicit channel(size_t capacity = capacity_max) :
    capacity_(capacity) {}

    channel(const channel&) = delete;
    channel& operator=(const channel&) = delete;

    /**
     * @brief 尝试发送消息（非阻塞）
     * @param value 要发送的消息
     * @return 成功返回 true，通道已满、已关闭或无缓冲时返回 false
     */
    bool try_write(T value) {
        if (capacity_ == 0) {
            return false;
        }
        unique_lock<mutex> lock{control_mutex_};
        if (closed_.load(memory_order_acquire) || size_.load(memory_order_acquire) >= capacity_) {
            return false;
        }
        inner::channel_read_node<T>* wake_reader{nullptr};
        if (deliver_locked(_NEFORCE move(value), wake_reader)) {
            lock.unlock_quiet();
            if (wake_reader != nullptr) {
                wake_reader->wake();
            }
            return true;
        }
        queue_.push_back(_NEFORCE move(value));
        size_.fetch_add(1, memory_order_relaxed);
        lock.unlock_quiet();
        not_empty_.notify_one();
        return true;
    }

    /**
     * @brief 发送消息（阻塞直到空间可用或通道关闭）
     * @param value 要发送的消息
     * @return 成功返回 true，通道关闭或消息入队失败返回 false
     */
    bool write(T value) {
        unique_lock<mutex> lock{control_mutex_};
        for (;;) {
            if (closed_.load(memory_order_acquire)) {
                return false;
            }
            inner::channel_read_node<T>* wake_reader{nullptr};
            T current = _NEFORCE move(value);
            if (deliver_locked(_NEFORCE move(current), wake_reader)) {
                lock.unlock_quiet();
                if (wake_reader != nullptr) {
                    wake_reader->wake();
                }
                return true;
            }
            if (capacity_ == 0) {
                if (!handoff_.has_value()) {
                    handoff_.emplace(_NEFORCE move(current));
                    size_.store(1, memory_order_release);
                    not_empty_.notify_all();
                    not_full_.wait(lock,
                                   [this] { return !handoff_.has_value() || closed_.load(memory_order_acquire); });
                    return true;
                }
                not_full_.wait(lock, [this] { return !handoff_.has_value() || closed_.load(memory_order_acquire); });
                continue;
            }
            if (size_.load(memory_order_relaxed) < capacity_) {
                queue_.push_back(_NEFORCE move(current));
                size_.fetch_add(1, memory_order_relaxed);
                lock.unlock_quiet();
                not_empty_.notify_one();
                return true;
            }
            not_full_.wait(lock, [this] {
                return closed_.load(memory_order_acquire) || size_.load(memory_order_acquire) < capacity_;
            });
        }
    }

    /**
     * @brief 尝试读取消息（非阻塞）
     * @param out 输出消息
     * @return 成功返回 true
     */
    bool try_read(T& out) {
        unique_lock<mutex> lock{control_mutex_};
        optional<T> value;
        error_code error;
        inner::channel_write_node<T>* wake_writer{nullptr};
        if (!take_ready_locked(value, error, wake_writer)) {
            return false;
        }
        lock.unlock_quiet();
        if (wake_writer != nullptr) {
            wake_writer->wake();
            not_full_.notify_one();
        }
        if (!value.has_value()) {
            return false;
        }
        out = _NEFORCE move(*value);
        return true;
    }

    /**
     * @brief 读取消息（阻塞直到有数据或通道关闭）
     * @param out 输出消息
     * @return 成功返回 true，关闭且无数据返回 false
     */
    bool read(T& out) {
        unique_lock<mutex> lock{control_mutex_};
        for (;;) {
            optional<T> value;
            error_code error;
            inner::channel_write_node<T>* wake_writer{nullptr};
            if (take_ready_locked(value, error, wake_writer)) {
                lock.unlock_quiet();
                if (wake_writer != nullptr) {
                    wake_writer->wake();
                    not_full_.notify_one();
                }
                if (!value.has_value()) {
                    return false;
                }
                out = _NEFORCE move(*value);
                return true;
            }
            not_empty_.wait(lock, [this] {
                return closed_.load(memory_order_acquire) || !queue_.empty() || !writers_.empty() ||
                       handoff_.has_value();
            });
        }
    }

    /**
     * @brief 关闭通道
     */
    void close() noexcept {
        vector<inner::channel_read_node<T>*> readers;
        vector<inner::channel_write_node<T>*> writers;
        const auto aborted = error_code(static_cast<int>(errc::operation_canceled), generic_category());
        {
            unique_lock<mutex> lock{control_mutex_};
            closed_.store(true, memory_order_release);
            readers.assign(readers_.begin(), readers_.end());
            writers.assign(writers_.begin(), writers_.end());
            readers_.clear();
            writers_.clear();
            handoff_.reset();
            size_.store(0, memory_order_release);
            for (auto* node: readers) {
                if (node->claim()) {
                    node->set_error(aborted);
                }
            }
            for (auto* node: writers) {
                if (node->claim()) {
                    node->set_error(aborted);
                }
            }
        }
        not_empty_.notify_all();
        not_full_.notify_all();
        for (auto* node: readers) {
            node->wake();
        }
        for (auto* node: writers) {
            node->wake();
        }
    }

    /**
     * @brief 检查通道是否已关闭
     */
    NEFORCE_NODISCARD bool is_closed() const noexcept { return closed_.load(memory_order_acquire); }

    /**
     * @brief 当前缓冲消息数量
     */
    NEFORCE_NODISCARD size_t size() const noexcept { return size_.load(memory_order_acquire); }

    /**
     * @brief 检查缓冲区是否为空
     */
    NEFORCE_NODISCARD bool empty() const noexcept { return size() == 0; }

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 协程读取
     * @return 读等待器，结果类型为 result<T>
     */
    read_awaiter async_read() { return read_awaiter{*this}; }

    /**
     * @brief 协程写入
     * @param value 待写入的值
     * @return 写等待器，结果类型为 result<void>
     */
    write_awaiter async_write(T value) { return write_awaiter{*this, _NEFORCE move(value)}; }

    /**
     * @brief 注册读节点
     * @param node 读节点
     * @return 已同步投递返回 true
     */
    bool register_reader(inner::channel_read_node<T>* node) {
        unique_lock<mutex> lock{control_mutex_};
        optional<T> value;
        error_code error;
        inner::channel_write_node<T>* wake_writer{nullptr};
        if (take_ready_locked(value, error, wake_writer)) {
            if (!node->claim()) {
                if (!error) {
                    take_back_locked(_NEFORCE move(*value));
                }
                lock.unlock_quiet();
                if (wake_writer != nullptr) {
                    wake_writer->wake();
                }
                return false;
            }
            if (error) {
                node->set_error(error);
            } else {
                node->set_value(_NEFORCE move(*value));
            }
            lock.unlock_quiet();
            if (wake_writer != nullptr) {
                wake_writer->wake();
            }
            node->wake();
            return true;
        }
        readers_.push_back(node);
        return false;
    }

    /**
     * @brief 注册写节点
     * @param node 写节点
     * @return 已同步写入返回 true
     */
    bool register_writer(inner::channel_write_node<T>* node) {
        unique_lock<mutex> lock{control_mutex_};
        if (closed_.load(memory_order_acquire)) {
            if (node->claim()) {
                node->set_error(make_error_code(errc::broken_pipe));
                lock.unlock_quiet();
                node->wake();
                return true;
            }
            return false;
        }
        if (capacity_ == 0) {
            writers_.push_back(node);
            not_empty_.notify_all();
            return false;
        }
        if (size_.load(memory_order_relaxed) >= capacity_) {
            writers_.push_back(node);
            not_empty_.notify_all();
            return false;
        }
        if (!node->claim()) {
            return false;
        }
        T value;
        if (!node->take_value(value)) {
            return false;
        }
        inner::channel_read_node<T>* wake_reader{nullptr};
        if (deliver_locked(_NEFORCE move(value), wake_reader)) {
            lock.unlock_quiet();
            if (wake_reader != nullptr) {
                wake_reader->wake();
            }
            node->wake();
            return true;
        }
        queue_.push_back(_NEFORCE move(value));
        size_.fetch_add(1, memory_order_relaxed);
        lock.unlock_quiet();
        not_empty_.notify_one();
        node->wake();
        return true;
    }

    /**
     * @brief 从读队列移除节点
     * @param node 读节点
     */
    void remove_reader(inner::channel_read_node<T>* node) noexcept {
        unique_lock<mutex> lock{control_mutex_};
        for (auto it = readers_.begin(); it != readers_.end(); ++it) {
            if (*it == node) {
                readers_.erase(it);
                return;
            }
        }
    }

    /**
     * @brief 从写队列移除节点
     * @param node 写节点
     */
    void remove_writer(inner::channel_write_node<T>* node) noexcept {
        unique_lock<mutex> lock{control_mutex_};
        for (auto it = writers_.begin(); it != writers_.end(); ++it) {
            if (*it == node) {
                writers_.erase(it);
                return;
            }
        }
    }
#endif
};

/** @} */ // Channel

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_CHANNEL_HPP__
