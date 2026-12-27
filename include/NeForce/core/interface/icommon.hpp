#ifndef NEFORCE_CORE_INTERFACE_ICOMMON_HPP__
#define NEFORCE_CORE_INTERFACE_ICOMMON_HPP__

/**
 * @file icommon.hpp
 * @brief 基本接口基类
 *
 * 通过CRTP实现静态多态，派生类只需实现少数核心方法，
 * 即可自动获得补全的完整功能。
 */

#include "NeForce/core/hash/hash.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup CRTPInterfaces CRTP接口
 * @brief 提供基本功能的CRTP基类
 * @{
 */

/**
 * @struct ihashable
 * @brief 可哈希对象接口模板
 * @tparam T 派生类类型
 *
 * 派生类需要实现to_hash()方法，即可通过此接口自动获得哈希支持。
 * 该接口会自动特化hash模板，使对象可用于哈希相关操作如哈希容器。
 */
template <typename T>
struct ihashable {
private:
    constexpr const T& derived() const noexcept { return static_cast<const T&>(*this); }

public:
    /**
     * @brief 获取对象的哈希值
     * @return 哈希值
     *
     * 实际调用派生类的to_hash()方法
     */
    template <typename U = T>
    NEFORCE_NODISCARD constexpr size_t to_ihash() const noexcept(noexcept(static_cast<const U&>(*this).to_hash())) {
        return derived().to_hash();
    }
};

/** @} */ // CRTPInterfaces

/**
 * @addtogroup HashGeneric
 * @{
 */

/**
 * @brief ihashable的哈希特化
 * @tparam T 子类类型
 */
template <typename T>
struct hash<T, enable_if_t<is_base_of<ihashable<T>, T>::value>> {
    NEFORCE_NODISCARD constexpr size_t operator()(const T& obj) const noexcept(noexcept(obj.to_ihash())) {
        return obj.to_ihash();
    }
};

/** @} */ // HashGeneric

/**
 * @addtogroup CRTPInterfaces CRTP接口
 * @{
 */

/**
 * @struct icomparable
 * @brief 可比较对象接口模板
 * @tparam T 派生类类型
 *
 * 通过CRTP模式实现，派生类只需实现 equal_to(const T&) 和 less_than(const T&) 两个基本比较操作，
 * 即可自动获得所有比较运算符的完整实现。
 */
template <typename T>
struct icomparable {
private:
    constexpr const T& derived() const noexcept { return static_cast<const T&>(*this); }

public:
    /**
     * @brief 相等比较运算符
     * @param rhs 右操作数
     * @return 是否相等
     *
     * 调用派生类实现的operator ==进行相等性判断。
     */
    template <typename U = T>
    NEFORCE_NODISCARD constexpr bool operator==(const T& rhs) const
            noexcept(noexcept(static_cast<const U&>(*this).equal_to(rhs))) {
        return derived().equal_to(rhs);
    }

    /**
     * @brief 不等比较运算符
     * @param rhs 右操作数
     * @return 是否不相等
     *
     * 基于operator ==的结果取反得到不等比较结果。
     */
    template <typename U = T>
    NEFORCE_NODISCARD constexpr bool operator!=(const T& rhs) const
            noexcept(noexcept(!(static_cast<const U&>(*this).equal_to(rhs)))) {
        return !(derived().equal_to(rhs));
    }

    /**
     * @brief 小于比较运算符
     * @param rhs 右操作数
     * @return 是否小于右操作数
     *
     * 调用派生类实现的operator <进行小于比较。
     */
    template <typename U = T>
    NEFORCE_NODISCARD constexpr bool operator<(const T& rhs) const
            noexcept(noexcept(static_cast<const U&>(*this).less_than(rhs))) {
        return derived().less_than(rhs);
    }

    /**
     * @brief 大于比较运算符
     * @param rhs 右操作数
     * @return 是否大于右操作数
     *
     * 通过交换操作数并调用operator <来实现大于比较。
     */
    template <typename U = T>
    NEFORCE_NODISCARD constexpr bool operator>(const T& rhs) const
            noexcept(noexcept(rhs.less_than(static_cast<const U&>(*this)))) {
        return rhs.less_than(derived());
    }

    /**
     * @brief 小于等于比较运算符
     * @param rhs 右操作数
     * @return 是否小于等于右操作数
     *
     * 通过取反operator >的结果实现小于等于比较。
     */
    template <typename U = T>
    NEFORCE_NODISCARD constexpr bool operator<=(const T& rhs) const
            noexcept(noexcept(!(rhs.less_than(static_cast<const U&>(*this))))) {
        return !(rhs.less_than(derived()));
    }

    /**
     * @brief 大于等于比较运算符
     * @param rhs 右操作数
     * @return 是否大于等于右操作数
     *
     * 通过取反operator <的结果实现大于等于比较。
     */
    template <typename U = T>
    NEFORCE_NODISCARD constexpr bool operator>=(const T& rhs) const
            noexcept(noexcept(!(static_cast<const U&>(*this).less_than(rhs)))) {
        return !(derived().less_than(rhs));
    }
};

NEFORCE_BEGIN_INNER__
/// @cond
template <typename T, typename = void>
struct has_equal_to_impl : false_type {};

template <typename T>
struct has_equal_to_impl<T, void_t<decltype(declval<const T&>().equal_to(declval<const T&>()))>> : true_type {};

template <typename T, typename = void>
struct has_less_than_impl : false_type {};

template <typename T>
struct has_less_than_impl<T, void_t<decltype(declval<const T&>().less_than(declval<const T&>()))>> : true_type {};

template <typename T, typename = void>
struct has_member_equal : false_type {};

template <typename T>
struct has_member_equal<T, void_t<enable_if_t<has_equal_to_impl<T>::value>,
                                  decltype(declval<const T&>().operator==(declval<const T&>()))>> : true_type {};

template <typename T, typename = void>
struct has_member_not_equal : false_type {};

template <typename T>
struct has_member_not_equal<T, void_t<enable_if_t<has_equal_to_impl<T>::value>,
                                      decltype(declval<const T&>().operator!=(declval<const T&>()))>> : true_type {};

template <typename T, typename = void>
struct has_member_less : false_type {};

template <typename T>
struct has_member_less<T, void_t<enable_if_t<has_less_than_impl<T>::value>,
                                 decltype(declval<const T&>().operator<(declval<const T&>()))>> : true_type {};

template <typename T, typename = void>
struct has_member_greater : false_type {};

template <typename T>
struct has_member_greater<T, void_t<enable_if_t<has_less_than_impl<T>::value>,
                                    decltype(declval<const T&>().operator>(declval<const T&>()))>> : true_type {};

template <typename T, typename = void>
struct has_member_less_equal : false_type {};

template <typename T>
struct has_member_less_equal<T, void_t<enable_if_t<has_less_than_impl<T>::value>,
                                       decltype(declval<const T&>().operator<=(declval<const T&>()))>> : true_type {};

template <typename T, typename = void>
struct has_member_greater_equal : false_type {};

template <typename T>
struct has_member_greater_equal<T, void_t<enable_if_t<has_less_than_impl<T>::value>,
                                          decltype(declval<const T&>().operator>=(declval<const T&>()))>> : true_type {
};
/// @endcond
NEFORCE_END_INNER__

template <typename T, enable_if_t<is_base_of_v<icomparable<T>, T> && !inner::has_member_equal<T>::value, int> = 0>
NEFORCE_NODISCARD constexpr bool operator==(const T& lhs, const T& rhs) {
    return lhs.equal_to(rhs);
}

template <typename T, enable_if_t<is_base_of_v<icomparable<T>, T> && !inner::has_member_not_equal<T>::value, int> = 0>
NEFORCE_NODISCARD constexpr bool operator!=(const T& lhs, const T& rhs) {
    return !(lhs.equal_to(rhs));
}

template <typename T, enable_if_t<is_base_of_v<icomparable<T>, T> && !inner::has_member_less<T>::value, int> = 0>
NEFORCE_NODISCARD constexpr bool operator<(const T& lhs, const T& rhs) {
    return lhs.less_than(rhs);
}

template <typename T, enable_if_t<is_base_of_v<icomparable<T>, T> && !inner::has_member_greater<T>::value, int> = 0>
NEFORCE_NODISCARD constexpr bool operator>(const T& lhs, const T& rhs) {
    return rhs.less_than(lhs);
}

template <typename T, enable_if_t<is_base_of_v<icomparable<T>, T> && !inner::has_member_less_equal<T>::value, int> = 0>
NEFORCE_NODISCARD constexpr bool operator<=(const T& lhs, const T& rhs) {
    return !(rhs.less_than(lhs));
}

template <typename T,
          enable_if_t<is_base_of_v<icomparable<T>, T> && !inner::has_member_greater_equal<T>::value, int> = 0>
NEFORCE_NODISCARD constexpr bool operator>=(const T& lhs, const T& rhs) {
    return !(lhs.less_than(rhs));
}


/**
 * @struct icommon
 * @brief 通用接口，同时具备可比较和可哈希功能
 * @tparam T 派生类类型
 *
 * 这是一个便利类，同时继承自icomparable和ihashable，
 * 为派生类提供完整的比较和哈希支持。派生类需实现三个核心方法：
 * equal_to(const T&), less_than(const T&) 和 to_hash()。
 */
template <typename T>
struct icommon : public icomparable<T>, public ihashable<T> {};

/** @} */ // CRTPInterfaces

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_INTERFACE_ICOMMON_HPP__
