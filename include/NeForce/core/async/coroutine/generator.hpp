#ifndef NEFORCE_CORE_ASYNC_COROUTINE_GENERATOR_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_GENERATOR_HPP__

/**
 * @file generator.hpp
 * @brief 协程工具
 *
 * 本文件提供了协程的异步工具，包括：
 * - generator<T> 懒序列生成器
 */

#include "NeForce/core/async/coroutine/cancellation.hpp"
#include "NeForce/core/async/coroutine/coroutine.hpp"
#include "NeForce/core/async/coroutine/frame_alloc.hpp"
#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/exception/exception_ptr.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/core/async/coroutine/task.hpp"
#include "NeForce/core/utility/tuple.hpp"
#ifdef NEFORCE_STANDARD_20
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

template <typename T>
class generator;

/// @cond
NEFORCE_BEGIN_INNER__

template <typename T, typename F>
generator<invoke_result_t<F, T>> generator_map(generator<T> source, F func);

template <typename T, typename Pred>
generator<T> generator_filter(generator<T> source, Pred pred);

template <typename T>
generator<T> generator_take(generator<T> source, size_t n);

template <typename T>
generator<T> generator_skip(generator<T> source, size_t n);

template <typename T>
generator<T> generator_chain(generator<T> source, generator<T> other);

NEFORCE_END_INNER__
/// @endcond


/**
 * @class generator
 * @brief 懒序列生成器
 * @tparam T 元素类型
 *
 * 使用协程实现的懒序列生成器，支持范围for循环和组合操作。
 * 每次co_yield产生一个值，协程暂停直到下一次迭代。
 */
template <typename T>
class generator {
public:
    /**
     * @struct promise_type
     * @brief 生成器的promise类型
     */
    struct promise_type : coroutine_frame_alloc {
        optional<T> current_value; ///< 当前产生的值
        exception_ptr exception;   ///< 异常指针

        /**
         * @brief 获取生成器对象
         * @return 生成器对象
         */
        generator get_return_object() { return generator{coroutine_handle<promise_type>::from_promise(*this)}; }

        /**
         * @brief 初始暂停点
         * @return 总是暂停
         */
        suspend_always initial_suspend() noexcept { return {}; }

        /**
         * @brief 最终暂停点
         * @return 总是暂停
         */
        suspend_always final_suspend() noexcept { return {}; }

        /**
         * @brief 产生一个值
         * @param value 要产生的值
         * @return 总是暂停
         */
        suspend_always yield_value(T value) {
            current_value = _NEFORCE move(value);
            return {};
        }

        /**
         * @brief 返回void（生成器不返回值）
         */
        void return_void() noexcept {}

        /**
         * @brief 处理未捕获的异常
         */
        void unhandled_exception() { exception = _NEFORCE current_exception(); }
    };

    /**
     * @class iterator
     * @brief 生成器的输入迭代器
     */
    struct iterator {
        using iterator_category = input_iterator_tag;
        using value_type = T;
        using difference_type = ptrdiff_t;
        using pointer = T*;
        using reference = T&;

        coroutine_handle<promise_type> handle; ///< 协程句柄

        /**
         * @brief 默认构造函数
         */
        iterator() = default;

        /**
         * @brief 从协程句柄构造
         * @param h 协程句柄
         */
        explicit iterator(coroutine_handle<promise_type> h) :
        handle(h) {}

        /**
         * @brief 前置递增，恢复协程获取下一个值
         * @return 自身引用
         */
        iterator& operator++() {
            handle.resume();
            if (handle.done()) {
                handle = nullptr;
            }
            return *this;
        }

        /**
         * @brief 后置递增
         */
        void operator++(int) { ++(*this); }

        /**
         * @brief 解引用，获取当前值
         * @return 当前值的引用
         */
        T& operator*() const noexcept {
            NEFORCE_CONSTEXPR_ASSERT(handle.promise().current_value.has_value());
            return *handle.promise().current_value;
        }

        /**
         * @brief 箭头操作符
         * @return 指向当前值的指针
         */
        T* operator->() const noexcept { return &(*handle.promise().current_value); }

        /**
         * @brief 相等比较
         * @param other 另一个迭代器
         * @return 是否相等
         */
        bool operator==(const iterator& other) const noexcept { return handle == other.handle; }

        /**
         * @brief 不等比较
         * @param other 另一个迭代器
         * @return 是否不等
         */
        bool operator!=(const iterator& other) const noexcept { return !(*this == other); }
    };

private:
    coroutine_handle<promise_type> handle_; ///< 协程句柄

public:
    /**
     * @brief 从协程句柄构造
     * @param h 协程句柄
     */
    explicit generator(coroutine_handle<promise_type> h) :
    handle_(h) {}

    /**
     * @brief 移动构造函数
     * @param other 被移动的对象
     */
    generator(generator&& other) noexcept :
    handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    /**
     * @brief 移动赋值运算符
     * @param other 被移动的对象
     * @return 自身引用
     */
    generator& operator=(generator&& other) noexcept {
        if (addressof(other) == this) {
            return *this;
        }

        if (handle_) {
            handle_.destroy();
        }
        handle_ = other.handle_;
        other.handle_ = nullptr;

        return *this;
    }

    /**
     * @brief 析构函数，销毁协程
     */
    ~generator() {
        if (handle_) {
            handle_.destroy();
        }
    }

    generator(const generator&) = delete;
    generator& operator=(const generator&) = delete;

    /**
     * @brief 获取起始迭代器
     * @return 起始迭代器
     */
    iterator begin() {
        if (handle_) {
            handle_.resume();
            if (handle_.promise().exception) {
                _NEFORCE rethrow_exception(handle_.promise().exception);
            }
            if (handle_.done()) {
                return iterator{nullptr};
            }
        }
        return iterator{handle_};
    }

    /**
     * @brief 获取结束迭代器
     * @return 结束迭代器
     */
    iterator end() { return iterator{nullptr}; }

    /**
     * @brief 映射变换
     * @tparam F 函数类型
     * @param func 变换函数
     * @return 变换后的生成器
     */
    template <typename F>
    generator<invoke_result_t<F, T>> map(F func) {
        return inner::generator_map(move(*this), move(func));
    }

    /**
     * @brief 过滤
     * @tparam Pred 谓词类型
     * @param pred 谓词
     * @return 过滤后的生成器
     */
    template <typename Pred>
    generator filter(Pred pred) {
        return inner::generator_filter(move(*this), move(pred));
    }

    /**
     * @brief 取前n个元素
     * @param n 元素个数
     * @return 新的生成器
     */
    generator take(const size_t n) { return inner::generator_take(move(*this), n); }

    /**
     * @brief 跳过前n个元素
     * @param n 要跳过的个数
     * @return 新的生成器
     */
    generator skip(const size_t n) { return inner::generator_skip(move(*this), n); }

    /**
     * @brief 连接两个生成器
     * @param other 另一个生成器
     * @return 连接后的生成器
     */
    generator chain(generator other) { return inner::generator_chain(move(*this), move(other)); }

    /**
     * @brief 遍历每个元素
     * @tparam F 函数类型
     * @param func 要对每个元素执行的函数
     */
    template <typename F>
    void for_each(F&& func) {
        for (auto&& value: *this) {
            func(_NEFORCE forward<decltype(value)>(value));
        }
    }

    /**
     * @brief 折叠（归约）
     * @tparam Acc 累加器类型
     * @tparam F 函数类型
     * @param init 初始值
     * @param func 折叠函数
     * @return 折叠结果
     */
    template <typename Acc, typename F>
    Acc fold(Acc init, F&& func) {
        Acc result = _NEFORCE move(init);
        for (auto&& value: *this) {
            result = func(_NEFORCE move(result), _NEFORCE forward<decltype(value)>(value));
        }
        return result;
    }
};


/// @cond
NEFORCE_BEGIN_INNER__

template <typename T, typename F>
generator<invoke_result_t<F, T>> generator_map(generator<T> source, F func) {
    for (auto&& value: source) {
        co_yield func(_NEFORCE forward<decltype(value)>(value));
    }
}

template <typename T, typename Pred>
generator<T> generator_filter(generator<T> source, Pred pred) {
    for (auto&& value: source) {
        if (pred(value)) {
            co_yield _NEFORCE forward<decltype(value)>(value);
        }
    }
}

template <typename T>
generator<T> generator_take(generator<T> source, size_t n) {
    size_t count = 0;
    for (auto&& value: source) {
        if (count >= n) {
            break;
        }
        co_yield _NEFORCE forward<decltype(value)>(value);
        ++count;
    }
}

template <typename T>
generator<T> generator_skip(generator<T> source, size_t n) {
    size_t count = 0;
    for (auto&& value: source) {
        if (count < n) {
            ++count;
            continue;
        }
        co_yield _NEFORCE forward<decltype(value)>(value);
    }
}

template <typename T>
generator<T> generator_chain(generator<T> source, generator<T> other) {
    for (auto&& value: source) {
        co_yield _NEFORCE forward<decltype(value)>(value);
    }
    for (auto&& value: other) {
        co_yield _NEFORCE forward<decltype(value)>(value);
    }
}

NEFORCE_END_INNER__
/// @endcond

/** @} */ // Coroutine

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_STANDARD_20
#endif // NEFORCE_CORE_ASYNC_COROUTINE_GENERATOR_HPP__
