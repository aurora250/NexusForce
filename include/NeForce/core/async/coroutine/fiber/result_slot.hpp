#ifndef NEFORCE_CORE_ASYNC_COROUTINE_RESULT_SLOT_HPP__
#define NEFORCE_CORE_ASYNC_COROUTINE_RESULT_SLOT_HPP__

/**
 * @file result_slot.hpp
 * @brief 有栈协程的结果槽
 */

#include "NeForce/core/async/coroutine/fiber/config.hpp"
#include "NeForce/core/exception/exception_ptr.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__
NEFORCE_BEGIN_INNER__

/**
 * @struct result_slot
 * @brief 非 void 结果槽
 * @tparam T 结果类型
 */
template <typename T>
struct result_slot {
    optional<T> value{};       ///< 结果
    exception_ptr exception;   ///< 异常

    void set_value(T v) { value.emplace(_NEFORCE move(v)); }
    void set_exception(exception_ptr e) { exception = _NEFORCE move(e); }

    NEFORCE_NODISCARD bool failed() const noexcept { return static_cast<bool>(exception); }

    void take(void* out) {
        if (!failed()) {
            *static_cast<T*>(out) = _NEFORCE move(*value);
        }
    }
};

/**
 * @struct result_slot
 * @brief void 结果槽
 */
template <>
struct result_slot<void> {
    exception_ptr exception; ///< 异常

    void set_value() {}
    void set_exception(exception_ptr e) { exception = _NEFORCE move(e); }
    NEFORCE_NODISCARD bool failed() const noexcept { return static_cast<bool>(exception); }
    void take(void* /*unused*/) {}
};

NEFORCE_END_INNER__
NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_COROUTINE_RESULT_SLOT_HPP__
