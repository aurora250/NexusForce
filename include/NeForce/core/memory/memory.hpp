#ifndef NEFORCE_CORE_MEMORY_MEMORY_HPP__
#define NEFORCE_CORE_MEMORY_MEMORY_HPP__

/**
 * @file memory.hpp
 * @brief 内存操作函数
 *
 * 此文件提供了低级别内存操作函数的实现，包括内存拷贝、移动、比较、填充等操作。
 * 这些函数类似于标准C库的memory函数，但提供constexpr支持和其他增强功能。
 */

#include "NeForce/core/exception/debug.hpp"
#include "NeForce/core/simd/memory.hpp"
#include "NeForce/core/typeinfo/type_traits.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup MemoryFunctions 内存操作函数
 * @brief 低级内存操作函数集合
 * @{
 */

/**
 * @brief 从源内存复制到目标内存
 * @param dest 目标内存指针
 * @param src 源内存指针
 * @param count 要复制的字节数
 * @return 目标内存的起始指针，如果参数无效则返回nullptr
 * @note 使用restrict关键字优化，要求源和目标内存不重叠，否则将产生未定义行为。
 */
NEFORCE_ALWAYS_INLINE NEFORCE_CONSTEXPR14 void* memory_copy(void* NEFORCE_RESTRICT dest,
                                                            const void* NEFORCE_RESTRICT src, size_t count) noexcept {
    if (count < 16) {
        if (dest == nullptr || src == nullptr) {
            return nullptr;
        }
        auto* d = static_cast<byte_t*>(dest);
        const auto* s = static_cast<const byte_t*>(src);
        if (is_constant_evaluated()) {
            for (size_t i = 0; i < count; ++i) {
                // NOLINTNEXTLINE(clang-analyzer-core.uninitialized.Assign)
                d[i] = s[i];
            }
            return dest;
        }
        if (count >= 8) {
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
            d[3] = s[3];
            d[4] = s[4];
            d[5] = s[5];
            d[6] = s[6];
            d[7] = s[7];
            d += 8;
            s += 8;
            count -= 8;
        }
        if (count >= 4) {
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
            d[3] = s[3];
            d += 4;
            s += 4;
            count -= 4;
        }
        if (count >= 2) {
            d[0] = s[0];
            d[1] = s[1];
            d += 2;
            s += 2;
            count -= 2;
        }
        if (count != 0) {
            *d = *s;
        }
        return dest;
    }
    if (!is_constant_evaluated()) {
        return simd::memory_copy(dest, src, count);
    }
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }

    void* res = dest;
    auto* dest_v = static_cast<volatile byte_t*>(dest);
    const auto* src_v = static_cast<const volatile byte_t*>(src);
    while (count-- != 0U) {
        // NOLINTNEXTLINE(clang-analyzer-core.uninitialized.Assign)
        *dest_v = *src_v;
        dest_v++;
        src_v++;
    }
    return res;
}

/**
 * @brief 从源内存复制到目标内存
 * @tparam T 目标类型
 * @param dest 目标内存指针
 * @param src 源内存指针
 * @return 目标内存的起始指针，如果参数无效则返回nullptr
 * @note 使用restrict关键字优化，要求源和目标内存不重叠，否则将产生未定义行为。
 */
template <typename T>
NEFORCE_CONSTEXPR14 void* memory_copy(T* NEFORCE_RESTRICT dest, const T* NEFORCE_RESTRICT src) noexcept {
    return _NEFORCE memory_copy(dest, src, sizeof(T));
}

/**
 * @brief 从源内存复制到目标内存并返回复制结束位置
 * @param dest 目标内存指针
 * @param src 源内存指针
 * @param count 要复制的字节数
 * @return 目标内存复制结束后的下一个位置指针，如果参数无效则返回nullptr
 * @note 使用restrict关键字优化，要求源和目标内存不重叠，否则将产生未定义行为。
 */
NEFORCE_ALWAYS_INLINE NEFORCE_CONSTEXPR14 void*
memory_copy_offset(void* NEFORCE_RESTRICT dest, const void* NEFORCE_RESTRICT src, size_t count) noexcept {
    if (!is_constant_evaluated()) {
        return simd::memory_copy_offset(dest, src, count);
    }
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }

    auto* dest_v = static_cast<volatile byte_t*>(dest);
    const auto* src_v = static_cast<const volatile byte_t*>(src);
    while (count-- != 0U) {
        *dest_v = *src_v;
        dest_v++;
        src_v++;
    }
    return (void*) dest_v;
}

/**
 * @brief 从源内存复制到目标内存，直到遇到特定字节
 * @param dest 目标内存指针
 * @param src 源内存指针
 * @param value 停止字节
 * @param count 最大复制字节数
 * @return 目标内存中停止字符后的下一个位置指针，如果没有找到字节则返回nullptr
 */
NEFORCE_CONSTEXPR14 void* memory_copy_until(void* dest, const void* src, const byte_t value, size_t count) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }

    auto* dest_v = static_cast<volatile byte_t*>(dest);
    const auto* src_v = static_cast<const volatile byte_t*>(src);

    while (count-- != 0U) {
        const byte_t current = *src_v;
        *dest_v = current;
        if (current == value) {
            return (void*) (++dest_v);
        }
        dest_v++;
        src_v++;
    }
    return nullptr;
}

/**
 * @brief 比较两个内存区域的内容
 * @param lhs 左侧内存指针
 * @param rhs 右侧内存指针
 * @param count 要比较的字节数
 * @return 比较结果：
 *         - 正数：左侧内存大于右侧内存
 *         - 负数：左侧内存小于右侧内存
 *         - 0：两个内存区域相等
 */
NEFORCE_ALWAYS_INLINE NEFORCE_PURE_FUNCTION NEFORCE_CONSTEXPR14 int memory_compare(const void* lhs, const void* rhs,
                                                                                   size_t count) noexcept {
    if (!is_constant_evaluated()) {
        return simd::memory_compare(lhs, rhs, count);
    }
    if (lhs == nullptr && rhs == nullptr) {
        return 0;
    }
    if (lhs == nullptr) {
        return -1;
    }
    if (rhs == nullptr) {
        return 1;
    }

    while (count-- != 0U) {
        if (*static_cast<const byte_t*>(lhs) != *static_cast<const byte_t*>(rhs)) {
            return *static_cast<const byte_t*>(lhs) - *static_cast<const byte_t*>(rhs);
        }
        lhs = static_cast<const byte_t*>(lhs) + 1;
        rhs = static_cast<const byte_t*>(rhs) + 1;
    }
    return 0;
}

/**
 * @brief 比较两个内存区域的内容
 * @tparam T 比较类型
 * @param lhs 左侧内存指针
 * @param rhs 右侧内存指针
 * @return 比较结果：
 *         - 正数：左侧内存大于右侧内存
 *         - 负数：左侧内存小于右侧内存
 *         - 0：两个内存区域相等
 */
template <typename T>
NEFORCE_PURE_FUNCTION NEFORCE_CONSTEXPR14 int memory_compare(const T& lhs, const T& rhs) noexcept {
    return _NEFORCE memory_compare(&lhs, &rhs, sizeof(T));
}

/**
 * @brief 恒定时间比较两个内存区域
 * @param lhs 左侧内存指针
 * @param rhs 右侧内存指针
 * @param count 要比较的字节数，count 大于 0 时指针不可为空
 * @return 两个内存区域内容完全相同返回 true
 * @warning 调用者需保证 count 不大于两个内存区域的实际大小
 */
NEFORCE_NODISCARD inline bool constant_time_equal(const void* lhs, const void* rhs, size_t count) noexcept {
    const auto* left = static_cast<const volatile byte_t*>(lhs);
    const auto* right = static_cast<const volatile byte_t*>(rhs);
    byte_t difference = 0;
    for (size_t index = 0; index < count; ++index) {
        difference = static_cast<byte_t>(difference | static_cast<byte_t>(left[index] ^ right[index]));
    }
    return difference == 0U;
}

/**
 * @brief 从源内存移动数据到目标内存
 * @param dest 目标内存指针
 * @param src 源内存指针
 * @param count 要移动的字节数
 * @return 目标内存的起始指针，如果参数无效则返回nullptr
 * @note 支持重叠区域，当dest < src时从前向后复制，当dest > src时从后向前复制。
 */
NEFORCE_ALWAYS_INLINE NEFORCE_CONSTEXPR14 void* memory_move(void* dest, const void* src, size_t count) noexcept {
    if (!is_constant_evaluated()) {
        return simd::memory_move(dest, src, count);
    }
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }

    void* res = dest;
    auto* dest_v = static_cast<volatile byte_t*>(dest);
    const auto* src_v = static_cast<const volatile byte_t*>(src);
    if (dest_v < src_v) {
        while (count-- != 0U) {
            *dest_v = *src_v;
            dest_v = dest_v + 1;
            src_v = src_v + 1;
        }
    } else if (dest_v > src_v) {
        while (count-- != 0U) {
            *(dest_v + count) = *(src_v + count);
        }
    }
    return res;
}

/**
 * @brief 使用指定字节填充内存区域
 * @param dest 目标内存指针
 * @param value 填充字节
 * @param count 要填充的字节数
 * @return 目标内存的起始指针，如果参数无效则返回nullptr
 */
NEFORCE_ALWAYS_INLINE NEFORCE_CONSTEXPR14 void* memory_set(void* dest, const byte_t value, size_t count) noexcept {
    if (count < 16) {
        if (dest == nullptr) {
            return nullptr;
        }
        auto* d = static_cast<byte_t*>(dest);
        if (is_constant_evaluated()) {
            for (size_t i = 0; i < count; ++i) {
                d[i] = value;
            }
            return dest;
        }
        if (count >= 8) {
            d[0] = value;
            d[1] = value;
            d[2] = value;
            d[3] = value;
            d[4] = value;
            d[5] = value;
            d[6] = value;
            d[7] = value;
            d += 8;
            count -= 8;
        }
        if (count >= 4) {
            d[0] = value;
            d[1] = value;
            d[2] = value;
            d[3] = value;
            d += 4;
            count -= 4;
        }
        if (count >= 2) {
            d[0] = value;
            d[1] = value;
            d += 2;
            count -= 2;
        }
        if (count != 0) {
            *d = value;
        }
        return dest;
    }
    if (!is_constant_evaluated()) {
        return simd::memory_set(dest, value, count);
    }
    if (dest == nullptr) {
        return nullptr;
    }

    void* ret = static_cast<byte_t*>(dest);
    auto* dest_v = static_cast<volatile byte_t*>(dest);
    while (count-- != 0U) {
        *dest_v = value;
        dest_v = dest_v + 1;
    }
    return ret;
}

/**
 * @brief 将内存区域清零
 * @param dest 目标内存指针
 * @param count 要清零的字节数
 *
 * 清零内存区域。如果参数无效则不执行任何操作。
 */
NEFORCE_CONSTEXPR14 void memory_zero(void* dest, const size_t count) noexcept {
    if (!is_constant_evaluated()) {
        simd::memory_zero(dest, count);
        return;
    }
    if (dest == nullptr) {
        return;
    }

    auto* const dest_v = static_cast<volatile byte_t*>(dest);
    for (size_t i = 0; i < count; ++i) {
        dest_v[i] = static_cast<byte_t>(0);
    }
}

/**
 * @brief 将内存区域清零
 * @tparam T 目标类型
 * @param dest 目标内存指针
 *
 * 清零内存区域。如果参数无效则不执行任何操作。
 */
template <typename T>
NEFORCE_CONSTEXPR14 void memory_zero(T* dest) noexcept {
    _NEFORCE memory_zero(dest, sizeof(T));
}

/**
 * @brief 在内存中搜索特定字节
 * @param dest 要搜索的内存指针
 * @param value 要搜索的字节
 * @param count 要搜索的字节数
 * @return 指向第一个匹配字节的指针，如果没有找到则返回nullptr
 */
NEFORCE_ALWAYS_INLINE NEFORCE_PURE_FUNCTION NEFORCE_CONSTEXPR14 const void*
memory_find(const void* dest, const byte_t value, size_t count) noexcept {
    if (!is_constant_evaluated()) {
        return simd::memory_find(dest, value, count);
    }
    if (dest == nullptr) {
        return nullptr;
    }
    const auto* p = static_cast<const byte_t*>(dest);
    while (count-- != 0U) {
        if (*p == value) {
            return p;
        }
        p++;
    }
    return nullptr;
}

/**
 * @brief 在内存中搜索子模式
 * @param data 要搜索的内存指针
 * @param data_len 要搜索的内存长度
 * @param pattern 要搜索的模式指针
 * @param pattern_len 模式长度
 * @return 指向第一个匹配模式起始位置的指针，如果没有找到则返回nullptr
 */
NEFORCE_CONSTEXPR14 const void* memory_find_pattern(const void* data, const size_t data_len, const void* pattern,
                                                    const size_t pattern_len) noexcept {
    if (!is_constant_evaluated()) {
        return simd::memory_find_pattern(data, data_len, pattern, pattern_len);
    }
    if (data == nullptr || pattern == nullptr || data_len == 0 || pattern_len == 0 || pattern_len > data_len) {
        return nullptr;
    }

    const auto* const data_ptr = static_cast<const byte_t*>(data);
    const auto* const pattern_ptr = static_cast<const byte_t*>(pattern);
    const size_t last_possible = data_len - pattern_len + 1;

    for (size_t i = 0; i < last_possible; ++i) {
        if (data_ptr[i] == pattern_ptr[0]) {
            bool match = true;
            for (size_t j = 1; j < pattern_len; ++j) {
                if (data_ptr[i + j] != pattern_ptr[j]) {
                    match = false;
                    break;
                }
            }
            if (match) {
                return data_ptr + i;
            }
        }
    }
    return nullptr;
}

/**
 * @brief 执行内存层的类型转换
 * @tparam To 目标类型
 * @tparam From 源类型
 * @param value 要转换的值
 * @return 转换后的值
 * @note 要求两个类型大小相同且都是平凡可复制的。
 *
 * 将源类型的位表示重新解释为目标类型的表示。
 */
template <typename To, typename From>
NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 To memory_cast(const From& value) noexcept {
    static_assert(sizeof(To) == sizeof(From), "types must have the same size");
    static_assert(is_trivially_copyable_v<To>, "To type must be trivially copyable");
    static_assert(is_trivially_copyable_v<From>, "From type must be trivially copyable");

#ifdef NEFORCE_STANDARD_20
    return __builtin_bit_cast(To, value);
#else
    static_assert(is_default_constructible_v<To>, "To type must be default constructible");

    To result{};
    _NEFORCE memory_copy(&result, &value, sizeof(To));
    return result;
#endif
}

/** @} */ // MemoryFunctions

/**
 * @defgroup CharCaseConversion 字符转换
 * @brief 字符大小写转换函数
 * @{
 */

/**
 * @brief 将字符转换为小写
 * @tparam CharT 字符类型
 * @param c 要转换的字符
 * @return 转换后的小写字符，如果无法转换则返回原字符
 *
 * 将A-Z转换为a-z，其他字符保持不变。
 */
template <typename CharT>
NEFORCE_CONST_FUNCTION NEFORCE_CONSTEXPR14 CharT to_lowercase(const CharT c) noexcept {
    static_assert(is_character_v<CharT>, "character type is necessary");
    using UT = make_unsigned_t<CharT>;
    const auto uc = static_cast<UT>(c);
    if (uc >= static_cast<UT>('A') && uc <= static_cast<UT>('Z')) {
        return static_cast<CharT>(uc | 0x20);
    }
    return c;
}

/**
 * @brief 将字符转换为大写
 * @tparam CharT 字符类型
 * @param c 要转换的字符
 * @return 转换后的大写字符，如果无法转换则返回原字符
 *
 * 将a-z转换为A-Z，其他字符保持不变。
 */
template <typename CharT>
NEFORCE_CONST_FUNCTION NEFORCE_CONSTEXPR14 CharT to_uppercase(const CharT c) noexcept {
    static_assert(is_character_v<CharT>, "character type is necessary");
    using UT = make_unsigned_t<CharT>;
    const auto uc = static_cast<UT>(c);
    if (uc >= static_cast<UT>('a') && uc <= static_cast<UT>('z')) {
        return static_cast<CharT>(uc & 0xDF);
    }
    return c;
}

/** @} */ // CharCaseConversion

/**
 * @defgroup StringOperations 字符串操作
 * @brief 字符串操作函数的实现
 * @{
 */

/**
 * @brief 复制字符串
 * @tparam CharT 字符类型
 * @param dest 目标字符串指针
 * @param src 源字符串指针
 * @return 目标字符串指针
 * @note 使用restrict关键字优化，要求源和目标内存不重叠，否则将产生未定义行为。
 *
 * 将源字符串复制到目标缓冲区，包括终止空字符。
 * 如果任一指针为空，返回空指针。
 */
template <typename CharT>
constexpr CharT* string_copy(CharT* NEFORCE_RESTRICT dest, const CharT* NEFORCE_RESTRICT src) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }
    CharT* ret = dest;
    while (*src != static_cast<CharT>(0)) {
        *dest = *src;
        ++dest;
        ++src;
    }
    *dest = *src;
    return ret;
}

/**
 * @brief 复制指定长度的字符串
 * @tparam CharT 字符类型
 * @param dest 目标字符串指针
 * @param src 源字符串指针
 * @param count 要复制的最大字符数
 * @return 目标字符串指针
 *
 * 复制最多 count 个字符，如果源字符串长度小于 count，用空字符填充剩余位置。
 * 如果源字符串长度大于等于 count，不会自动添加终止空字符。
 *
 * @note 使用restrict关键字优化，要求源和目标内存不重叠，否则将产生未定义行为。
 */
template <typename CharT>
constexpr CharT* string_copy(CharT* NEFORCE_RESTRICT dest, const CharT* NEFORCE_RESTRICT src,
                             const size_t count) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }

    CharT* ret = dest;
    size_t i = 0;
    while (i < count && *src != static_cast<CharT>(0)) {
        *dest = *src;
        ++dest;
        ++src;
        i++;
    }

    while (i < count) {
        *dest = static_cast<CharT>(0);
        ++dest;
        i++;
    }
    return ret;
}

/**
 * @brief 复制字符串并返回指向结尾的指针
 * @tparam CharT 字符类型
 * @param dest 目标字符串指针
 * @param src 源字符串指针
 * @return 指向目标字符串结尾的指针，终止空字符之前
 * @note 使用restrict关键字优化，要求源和目标内存不重叠，否则将产生未定义行为。
 */
template <typename CharT>
constexpr CharT* string_copy_offset(CharT* NEFORCE_RESTRICT dest, const CharT* NEFORCE_RESTRICT src) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }
    while (*src != static_cast<CharT>(0)) {
        *dest = *src;
        ++dest;
        ++src;
    }
    *dest = *src;
    return dest - 1;
}

/**
 * @brief 复制指定长度的字符串并返回指向结尾的指针
 * @tparam CharT 字符类型
 * @param dest 目标字符串指针
 * @param src 源字符串指针
 * @param count 要复制的最大字符数
 * @return 指向目标字符串第 count 个字符的指针
 * @note 使用restrict关键字优化，要求源和目标内存不重叠，否则将产生未定义行为。
 */
template <typename CharT>
constexpr CharT* string_copy_offset(CharT* NEFORCE_RESTRICT dest, const CharT* NEFORCE_RESTRICT src,
                                    const size_t count) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }

    size_t i = 0;
    while (i < count && *src != static_cast<CharT>(0)) {
        *dest = *src;
        ++dest;
        ++src;
        i++;
    }

    while (i < count) {
        *dest = static_cast<CharT>(0);
        ++dest;
        i++;
    }
    return dest;
}

/**
 * @brief 比较两个字符串
 * @tparam CharT 字符类型
 * @param dest 第一个字符串指针
 * @param src 第二个字符串指针
 * @return 比较结果
 *          - 正数：第一个字符串大于第二个
 *          - 负数：第一个字符串小于第二个
 *          - 零：两个字符串相等
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION NEFORCE_CONSTEXPR14 int string_compare(const CharT* dest, const CharT* src) noexcept {
    if (!is_constant_evaluated()) {
        return simd::string_compare(dest, src);
    }
    if (dest == nullptr && src == nullptr) {
        return 0;
    }
    if (dest == nullptr) {
        return -1;
    }
    if (src == nullptr) {
        return 1;
    }

    while (*dest == *src) {
        if (*dest == static_cast<CharT>(0)) {
            return 0;
        }
        ++dest;
        ++src;
    }
    if (*dest > *src) {
        return 1;
    }
    return -1;
}

/**
 * @brief 比较两个字符串的前n个字符
 * @tparam CharT 字符类型
 * @param dest 第一个字符串指针
 * @param src 第二个字符串指针
 * @param count 要比较的字符数
 * @return 比较结果
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION NEFORCE_CONSTEXPR14 int string_compare(const CharT* dest, const CharT* src,
                                                             const size_t count) noexcept {
    if (!is_constant_evaluated()) {
        return simd::string_compare(dest, src, count);
    }
    if (dest == nullptr && src == nullptr) {
        return 0;
    }
    if (dest == nullptr) {
        return -1;
    }
    if (src == nullptr) {
        return 1;
    }

    if (count == 0) {
        return 0;
    }

    size_t i = 0;
    while (i < count) {
        if (dest[i] != src[i]) {
            if (dest[i] == static_cast<CharT>(0) || src[i] == static_cast<CharT>(0)) {
                return 0;
            }
            return dest[i] < src[i] ? -1 : 1;
        }
        if (dest[i] == static_cast<CharT>(0)) {
            return 0;
        }
        ++i;
    }
    return 0;
}

/**
 * @brief 忽略大小写比较两个字符串
 * @tparam CharT 字符类型
 * @param s1 第一个字符串指针
 * @param s2 第二个字符串指针
 * @return 比较结果
 *          - 正数：第一个字符串大于第二个
 *          - 负数：第一个字符串小于第二个
 *          - 零：两个字符串相等
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr int string_compare_ignore_case(const CharT* s1, const CharT* s2) noexcept {
    if (s1 == nullptr && s2 == nullptr) {
        return 0;
    }
    if (s1 == nullptr) {
        return -1;
    }
    if (s2 == nullptr) {
        return 1;
    }

    while (*s1 && *s2) {
        const CharT c1 = _NEFORCE to_lowercase(*s1);
        const CharT c2 = _NEFORCE to_lowercase(*s2);
        if (c1 < c2) {
            return -1;
        }
        if (c1 > c2) {
            return 1;
        }
        ++s1;
        ++s2;
    }
    return *s1 == *s2 ? 0 : *s1 < *s2 ? -1 : 1;
}

/**
 * @brief 忽略大小写比较两个字符串的前n个字符
 * @tparam CharT 字符类型
 * @param s1 第一个字符串指针
 * @param s2 第二个字符串指针
 * @param count 要比较的字符数
 * @return 比较结果
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr int string_compare_ignore_case(const CharT* s1, const CharT* s2,
                                                               const size_t count) noexcept {
    if ((s1 == nullptr && s2 == nullptr) || count == 0) {
        return 0;
    }
    if (s1 == nullptr) {
        return -1;
    }
    if (s2 == nullptr) {
        return 1;
    }

    size_t i = 0;
    while (*s1 && *s2 && i < count - 1) {
        const CharT c1 = _NEFORCE to_lowercase(*s1);
        const CharT c2 = _NEFORCE to_lowercase(*s2);
        if (c1 < c2) {
            return -1;
        }
        if (c1 > c2) {
            return 1;
        }
        ++s1;
        ++s2;
        ++i;
    }
    if (i == count - 1) {
        return 0;
    }

    const CharT c1 = _NEFORCE to_lowercase(*s1);
    const CharT c2 = _NEFORCE to_lowercase(*s2);
    return c1 < c2 ? -1 : c1 > c2 ? 1 : 0;
}

/**
 * @brief 计算字符串长度
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @return 字符串长度，不包含终止空字符
 */
template <typename CharT>
NEFORCE_ALWAYS_INLINE NEFORCE_PURE_FUNCTION NEFORCE_CONSTEXPR14 size_t string_length(const CharT* str) noexcept {
    static_assert(is_character_v<CharT>, "CharT must be a character");
    if (!is_constant_evaluated()) {
        return simd::string_length(str);
    }
    if (str == nullptr) {
        return 0;
    }
    const CharT* p = str;
    while (*p != static_cast<CharT>(0)) {
        ++p;
    }
    return static_cast<size_t>(p - str);
}

/**
 * @brief 计算字符串的最大长度
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param max_len 最大搜索长度
 * @return 字符串长度，不超过max_len
 *
 * 计算字符串长度，但最多检查max_len个字符。
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr size_t string_length(const CharT* str, const size_t max_len) noexcept {
    const CharT* p = str;
    ptrdiff_t len = 0;
    while (*p != static_cast<CharT>(0) && len < max_len) {
        ++p;
        ++len;
    }
    return len;
}

/**
 * @brief 查找字符在字符串中首次出现的位置
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param chr 要查找的字符
 * @return 指向首次出现位置的指针，未找到或输入为空时返回空指针
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION NEFORCE_CONSTEXPR14 const CharT* string_find(const CharT* str, const CharT chr) noexcept {
    if (!is_constant_evaluated()) {
        return simd::string_find(str, chr);
    }
    if (str == nullptr) {
        return nullptr;
    }
    while (*str != static_cast<CharT>(0)) {
        if (*str == chr) {
            return str;
        }
        ++str;
    }
    if (*str == chr) {
        return str;
    }
    return nullptr;
}

/**
 * @brief 在前n个字符中查找字符首次出现的位置
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param chr 要查找的字符
 * @param count 要搜索的最大字符数
 * @return 指向首次出现位置的指针
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION NEFORCE_CONSTEXPR14 const CharT* string_find(const CharT* str, const CharT chr,
                                                                   const size_t count) noexcept {
    if (!is_constant_evaluated()) {
        return simd::string_find(str, chr, count);
    }
    if (str == nullptr || count == 0) {
        return nullptr;
    }

    for (size_t i = 0; i < count; ++i) {
        if (str[i] == chr) {
            return str + i;
        }
        if (str[i] == static_cast<CharT>(0)) {
            break;
        }
    }
    return nullptr;
}

/**
 * @brief 查找字符在字符串中最后出现的位置
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param chr 要查找的字符
 * @return 指向最后出现位置的指针，未找到或输入为空时返回空指针
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr const CharT* string_find_last(const CharT* str, const CharT chr) noexcept {
    if (str == nullptr) {
        return nullptr;
    }
    const CharT* last = nullptr;

    while (*str != static_cast<CharT>(0)) {
        if (*str == chr) {
            last = str;
        }
        ++str;
    }
    return last;
}

/**
 * @brief 查找字符串中第一个出现在指定字符集中的字符
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param accept 字符集指针
 * @return 指向第一个匹配字符的指针，未找到时返回空指针
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr CharT* string_find_any(CharT* str, const CharT* accept) noexcept {
    if (str == nullptr || *str == static_cast<CharT>(0) || accept == nullptr || *accept == static_cast<CharT>(0)) {
        return nullptr;
    }

    while (*str != static_cast<CharT>(0)) {
        const CharT* a = accept;
        while (*a != static_cast<CharT>(0)) {
            if (*str == *a) {
                return str;
            }
            ++a;
        }
        ++str;
    }
    return nullptr;
}

/**
 * @brief 查找子字符串在字符串中首次出现的位置
 * @tparam CharT 字符类型
 * @param dest 主字符串指针
 * @param src 子字符串指针
 * @return 指向子字符串首次出现位置的指针，未找到时返回空指针
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr const CharT* string_find_pattern(const CharT* dest, const CharT* src) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }
    const CharT* cur = dest;
    while (*cur) {
        const CharT* str1 = cur;
        const CharT* str2 = src;
        while (*str1 && *str2 && *str1 == *str2) {
            ++str1;
            ++str2;
        }
        if (*str2 == static_cast<CharT>(0)) {
            return cur;
        }
        ++cur;
    }
    return nullptr;
}

/**
 * @brief 忽略大小写查找子字符串在字符串中首次出现的位置
 * @tparam CharT 字符类型
 * @param dest 主字符串指针
 * @param src 子字符串指针
 * @return 指向子字符串首次出现位置的指针
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr const CharT* string_find_pattern_ignored_case(const CharT* dest,
                                                                              const CharT* src) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }
    if (*src == static_cast<CharT>(0)) {
        return dest;
    }

    const CharT* cur = dest;
    while (*cur) {
        const CharT* str1 = cur;
        const CharT* str2 = src;
        while (*str1 && *str2) {
            const CharT c1 = _NEFORCE to_lowercase(*str1);
            const CharT c2 = _NEFORCE to_lowercase(*str2);
            if (c1 != c2) {
                break;
            }
            ++str1;
            ++str2;
        }
        if (*str2 == static_cast<CharT>(0)) {
            return cur;
        }
        ++cur;
    }
    return nullptr;
}

/**
 * @brief 计算字符串开头包含在指定字符集中的字符数
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param accept 字符集指针
 * @return 开头连续出现在字符集中的字符数
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr size_t string_span_in(const CharT* str, const CharT* accept) noexcept {
    if (str == nullptr || *str == static_cast<CharT>(0) || accept == nullptr || *accept == static_cast<CharT>(0)) {
        return 0;
    }

    const CharT* original_str = str;
    while (*str != static_cast<CharT>(0)) {
        const CharT* a = accept;
        bool found = false;
        while (*a != static_cast<CharT>(0)) {
            if (*str == *a) {
                found = true;
                break;
            }
            ++a;
        }
        if (!found) {
            return static_cast<size_t>(str - original_str);
        }
        ++str;
    }
    return static_cast<size_t>(str - original_str);
}

/**
 * @brief 计算字符串开头不包含在指定字符集中的字符数
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param reject 排除字符集指针
 * @return 开头连续不出现在排除字符集中的字符数
 */
template <typename CharT>
NEFORCE_PURE_FUNCTION constexpr size_t string_span_not_in(const CharT* str, const CharT* reject) noexcept {
    if (str == nullptr || *str == static_cast<CharT>(0)) {
        return 0;
    }
    if (reject == nullptr || *reject == static_cast<CharT>(0)) {
        size_t len = 0;
        while (str[len] != static_cast<CharT>(0)) {
            ++len;
        }
        return len;
    }

    const CharT* original_str = str;
    while (*str != static_cast<CharT>(0)) {
        const CharT* r = reject;
        while (*r != static_cast<CharT>(0)) {
            if (*str == *r) {
                return static_cast<size_t>(str - original_str);
            }
            ++r;
        }
        ++str;
    }
    return static_cast<size_t>(str - original_str);
}

/**
 * @brief 将字符串中的所有字符设置为指定值
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param value 要设置的字符值
 * @return 原字符串指针
 */
template <typename CharT>
constexpr CharT* string_set(CharT* str, const CharT value) noexcept {
    if (str == nullptr) {
        return nullptr;
    }
    CharT* original = str;
    while (*str != static_cast<CharT>(0)) {
        *str = value;
        ++str;
    }
    return original;
}

/**
 * @brief 将字符串中的前n个字符设置为指定值
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @param value 要设置的字符值
 * @param count 要设置的字符数
 * @return 原字符串指针
 */
template <typename CharT>
constexpr CharT* string_set(CharT* str, const CharT value, const size_t count) noexcept {
    if (str == nullptr || count == 0) {
        return str;
    }
    for (size_t i = 0; i < count; ++i) {
        str[i] = value;
    }
    return str;
}

/**
 * @brief 反转字符串
 * @tparam CharT 字符类型
 * @param str 字符串指针
 * @return 反转后的字符串指针
 */
template <typename CharT>
constexpr CharT* string_reverse(CharT* str) noexcept {
    if (str == nullptr || *str == static_cast<CharT>(0)) {
        return str;
    }

    CharT* end = str;
    while (*end != static_cast<CharT>(0)) {
        ++end;
    }
    --end;
    while (str < end) {
        const CharT temp = *str;
        *str = *end;
        *end = temp;
        ++str;
        --end;
    }
    return str;
}

/**
 * @brief 连接两个字符串
 * @tparam CharT 字符类型
 * @param dest 目标字符串指针
 * @param src 源字符串指针
 * @return 目标字符串指针
 * @note 目标字符串指针必须有足够空间
 */
template <typename CharT>
constexpr CharT* string_concatenate(CharT* NEFORCE_RESTRICT dest, const CharT* NEFORCE_RESTRICT src) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }
    CharT* original_dest = dest;
    while (*dest != static_cast<CharT>(0)) {
        ++dest;
    }

    while (*src != static_cast<CharT>(0)) {
        *dest = *src;
        ++dest;
        ++src;
    }
    *dest = static_cast<CharT>(0);
    return original_dest;
}

/**
 * @brief 连接源字符串的前n个字符到目标字符串
 * @tparam CharT 字符类型
 * @param dest 目标字符串指针
 * @param src 源字符串指针
 * @param count 要连接的最大字符数
 * @return 目标字符串指针
 * @note 目标字符串指针必须有足够空间
 */
template <typename CharT>
constexpr CharT* string_concatenate(CharT* NEFORCE_RESTRICT dest, const CharT* NEFORCE_RESTRICT src,
                                    const size_t count) noexcept {
    if (dest == nullptr || src == nullptr) {
        return nullptr;
    }

    CharT* original_dest = dest;
    while (*dest != static_cast<CharT>(0)) {
        ++dest;
    }

    size_t copied = 0;
    while (*src != static_cast<CharT>(0) && copied < count) {
        *dest = *src;
        ++dest;
        ++src;
        ++copied;
    }
    *dest = static_cast<CharT>(0);
    return original_dest;
}

/** @} */ // StringOperations

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_MEMORY_MEMORY_HPP__
