#ifndef NEFORCE_CORE_SIMD_COMPARE_SCALAR_HPP__
#define NEFORCE_CORE_SIMD_COMPARE_SCALAR_HPP__
#include "NeForce/core/simd/scalar/lane.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SIMD__
NEFORCE_BEGIN_SCALAR__

/**
 * @addtogroup SIMD
 * @{
 */

#if defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64) && !defined(NEFORCE_SIMD_NEON)
/// @cond
NEFORCE_BEGIN_INNER__

NEFORCE_NOINLINE inline void copy_compare_bytes(void* const dst, const void* const src, const size_t size) noexcept {
    auto* d = static_cast<byte_t*>(dst);
    const auto* s = static_cast<const byte_t*>(src);
    for (size_t i = 0; i < size; ++i) {
        d[i] = s[i];
    }
}

template <typename Compare>
NEFORCE_NOINLINE void compare_f32_impl(vec128f_t& result, const vec128f_t& a, const vec128f_t& b,
                                       Compare compare) noexcept {
    alignas(16) float lhs[4];
    alignas(16) float rhs[4];
    alignas(16) uint32_t masks[4];
    copy_compare_bytes(lhs, lane_bytes(a), sizeof(lhs));
    copy_compare_bytes(rhs, lane_bytes(b), sizeof(rhs));
    for (int i = 0; i < 4; ++i) {
        masks[i] = compare(lhs[i], rhs[i]) ? 0xFFFFFFFFU : 0U;
    }
    copy_compare_bytes(lane_bytes(result), masks, sizeof(masks));
}

NEFORCE_END_INNER__
/// @endcond
#endif

/**
 * @brief 16 路 8-bit 相等比较
 * @param a 左操作数（16×i8）
 * @param b 右操作数（16×i8）
 * @return a == b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128_t cmpeq_i8(vec128_t a, vec128_t b) noexcept {
    vec128_t result;
    for (int i = 0; i < 16; ++i) {
        lane_bytes(result)[i] = (lane_bytes(a)[i] == lane_bytes(b)[i]) ? 0xFF : 0x00;
    }
    return result;
}

/**
 * @brief 8 路 16-bit 相等比较
 * @param a 左操作数（8×i16）
 * @param b 右操作数（8×i16）
 * @return a == b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128_t cmpeq_i16(vec128_t a, vec128_t b) noexcept {
    vec128_t result;
    for (int i = 0; i < 8; ++i) {
        lane_set<uint16_t>(result, i, (lane_get<int16_t>(a, i) == lane_get<int16_t>(b, i)) ? 0xFFFF : 0);
    }
    return result;
}

/**
 * @brief 4 路 32-bit 相等比较
 * @param a 左操作数（4×i32）
 * @param b 右操作数（4×i32）
 * @return a == b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128_t cmpeq_i32(vec128_t a, vec128_t b) noexcept {
    vec128_t result;
    for (int i = 0; i < 4; ++i) {
        lane_set<uint32_t>(result, i, (lane_get<int32_t>(a, i) == lane_get<int32_t>(b, i)) ? 0xFFFFFFFF : 0);
    }
    return result;
}

/**
 * @brief 2 路 64-bit 相等比较
 * @param a 左操作数（2×i64）
 * @param b 右操作数（2×i64）
 * @return a == b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128_t cmpeq_i64(vec128_t a, vec128_t b) noexcept {
    vec128_t result;
    for (int i = 0; i < 2; ++i) {
        lane_set<uint64_t>(result, i, (lane_get<int64_t>(a, i) == lane_get<int64_t>(b, i)) ? 0xFFFFFFFFFFFFFFFFULL : 0);
    }
    return result;
}

/**
 * @brief 16 路 8-bit 有符号大于比较
 * @param a 左操作数（16×i8）
 * @param b 右操作数（16×i8）
 * @return a > b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128_t cmpgt_i8(vec128_t a, vec128_t b) noexcept {
    vec128_t result;
    for (int i = 0; i < 16; ++i) {
        lane_bytes(result)[i] =
                (static_cast<int8_t>(lane_bytes(a)[i]) > static_cast<int8_t>(lane_bytes(b)[i])) ? 0xFF : 0x00;
    }
    return result;
}

/**
 * @brief 8 路 16-bit 有符号大于比较
 * @param a 左操作数（8×i16）
 * @param b 右操作数（8×i16）
 * @return a > b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128_t cmpgt_i16(vec128_t a, vec128_t b) noexcept {
    vec128_t result;
    for (int i = 0; i < 8; ++i) {
        lane_set<uint16_t>(result, i, (lane_get<int16_t>(a, i) > lane_get<int16_t>(b, i)) ? 0xFFFF : 0);
    }
    return result;
}

/**
 * @brief 4 路 32-bit 有符号大于比较
 * @param a 左操作数（4×i32）
 * @param b 右操作数（4×i32）
 * @return a > b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128_t cmpgt_i32(vec128_t a, vec128_t b) noexcept {
    vec128_t result;
    for (int i = 0; i < 4; ++i) {
        lane_set<uint32_t>(result, i, (lane_get<int32_t>(a, i) > lane_get<int32_t>(b, i)) ? 0xFFFFFFFF : 0);
    }
    return result;
}

/**
 * @brief 2 路 64-bit 有符号大于比较
 * @param a 左操作数（2×i64）
 * @param b 右操作数（2×i64）
 * @return a > b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128_t cmpgt_i64(vec128_t a, vec128_t b) noexcept {
    vec128_t result;
    for (int i = 0; i < 2; ++i) {
        lane_set<uint64_t>(result, i, (lane_get<int64_t>(a, i) > lane_get<int64_t>(b, i)) ? 0xFFFFFFFFFFFFFFFFULL : 0);
    }
    return result;
}

/**
 * @brief 4 路单精度浮点相等比较
 * @param a 左操作数（4×f32）
 * @param b 右操作数（4×f32）
 * @return a == b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128f_t cmpeq_f32(vec128f_t a, vec128f_t b) noexcept {
#if defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64) && defined(NEFORCE_SIMD_NEON)
    return vreinterpretq_f32_u32(vceqq_f32(a, b));
#elif defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64)
    vec128f_t result;
    inner::compare_f32_impl(result, a, b, [](const float lhs, const float rhs) { return lhs == rhs; });
    return result;
#else
    vec128f_t result;
    for (int i = 0; i < 4; ++i) {
        lane_set<uint32_t>(result, i, (lane_get<float>(a, i) == lane_get<float>(b, i)) ? 0xFFFFFFFFU : 0U);
    }
    return result;
#endif
}

/**
 * @brief 4 路单精度浮点大于比较
 * @param a 左操作数（4×f32）
 * @param b 右操作数（4×f32）
 * @return a > b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128f_t cmpgt_f32(vec128f_t a, vec128f_t b) noexcept {
#if defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64) && defined(NEFORCE_SIMD_NEON)
    return vreinterpretq_f32_u32(vcgtq_f32(a, b));
#elif defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64)
    vec128f_t result;
    inner::compare_f32_impl(result, a, b, [](const float lhs, const float rhs) { return lhs > rhs; });
    return result;
#else
    vec128f_t result;
    for (int i = 0; i < 4; ++i) {
        lane_set<uint32_t>(result, i, (lane_get<float>(a, i) > lane_get<float>(b, i)) ? 0xFFFFFFFFU : 0U);
    }
    return result;
#endif
}

/**
 * @brief 4 路单精度浮点大于等于比较
 * @param a 左操作数（4×f32）
 * @param b 右操作数（4×f32）
 * @return a >= b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128f_t cmpge_f32(vec128f_t a, vec128f_t b) noexcept {
#if defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64) && defined(NEFORCE_SIMD_NEON)
    return vreinterpretq_f32_u32(vcgeq_f32(a, b));
#elif defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64)
    vec128f_t result;
    inner::compare_f32_impl(result, a, b, [](const float lhs, const float rhs) { return lhs >= rhs; });
    return result;
#else
    vec128f_t result;
    for (int i = 0; i < 4; ++i) {
        lane_set<uint32_t>(result, i, (lane_get<float>(a, i) >= lane_get<float>(b, i)) ? 0xFFFFFFFFU : 0U);
    }
    return result;
#endif
}

/**
 * @brief 4 路单精度浮点小于比较
 * @param a 左操作数（4×f32）
 * @param b 右操作数（4×f32）
 * @return a < b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128f_t cmplt_f32(vec128f_t a, vec128f_t b) noexcept {
#if defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64) && defined(NEFORCE_SIMD_NEON)
    return vreinterpretq_f32_u32(vcltq_f32(a, b));
#elif defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64)
    vec128f_t result;
    inner::compare_f32_impl(result, a, b, [](const float lhs, const float rhs) { return lhs < rhs; });
    return result;
#else
    vec128f_t result;
    for (int i = 0; i < 4; ++i) {
        lane_set<uint32_t>(result, i, (lane_get<float>(a, i) < lane_get<float>(b, i)) ? 0xFFFFFFFFU : 0U);
    }
    return result;
#endif
}

/**
 * @brief 4 路单精度浮点小于等于比较
 * @param a 左操作数（4×f32）
 * @param b 右操作数（4×f32）
 * @return a <= b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128f_t cmple_f32(vec128f_t a, vec128f_t b) noexcept {
#if defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64) && defined(NEFORCE_SIMD_NEON)
    return vreinterpretq_f32_u32(vcleq_f32(a, b));
#elif defined(NEFORCE_COMPILER_MSVC) && defined(NEFORCE_ARCH_AARCH64)
    vec128f_t result;
    inner::compare_f32_impl(result, a, b, [](const float lhs, const float rhs) { return lhs <= rhs; });
    return result;
#else
    vec128f_t result;
    for (int i = 0; i < 4; ++i) {
        lane_set<uint32_t>(result, i, (lane_get<float>(a, i) <= lane_get<float>(b, i)) ? 0xFFFFFFFFU : 0U);
    }
    return result;
#endif
}

/**
 * @brief 2 路双精度浮点相等比较
 * @param a 左操作数（2×f64）
 * @param b 右操作数（2×f64）
 * @return a == b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128d_t cmpeq_f64(vec128d_t a, vec128d_t b) noexcept {
    vec128d_t result;
    for (int i = 0; i < 2; ++i) {
        lane_set<uint64_t>(result, i,
                           (lane_get<double>(a, i) == lane_get<double>(b, i)) ? 0xFFFFFFFFFFFFFFFFULL : 0ULL);
    }
    return result;
}

/**
 * @brief 2 路双精度浮点大于比较
 * @param a 左操作数（2×f64）
 * @param b 右操作数（2×f64）
 * @return a > b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128d_t cmpgt_f64(vec128d_t a, vec128d_t b) noexcept {
    vec128d_t result;
    for (int i = 0; i < 2; ++i) {
        lane_set<uint64_t>(result, i, (lane_get<double>(a, i) > lane_get<double>(b, i)) ? 0xFFFFFFFFFFFFFFFFULL : 0ULL);
    }
    return result;
}

/**
 * @brief 2 路双精度浮点大于等于比较
 * @param a 左操作数（2×f64）
 * @param b 右操作数（2×f64）
 * @return a >= b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128d_t cmpge_f64(vec128d_t a, vec128d_t b) noexcept {
    vec128d_t result;
    for (int i = 0; i < 2; ++i) {
        lane_set<uint64_t>(result, i,
                           (lane_get<double>(a, i) >= lane_get<double>(b, i)) ? 0xFFFFFFFFFFFFFFFFULL : 0ULL);
    }
    return result;
}

/**
 * @brief 2 路双精度浮点小于比较
 * @param a 左操作数（2×f64）
 * @param b 右操作数（2×f64）
 * @return a < b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128d_t cmplt_f64(vec128d_t a, vec128d_t b) noexcept {
    vec128d_t result;
    for (int i = 0; i < 2; ++i) {
        lane_set<uint64_t>(result, i, (lane_get<double>(a, i) < lane_get<double>(b, i)) ? 0xFFFFFFFFFFFFFFFFULL : 0ULL);
    }
    return result;
}

/**
 * @brief 2 路双精度浮点小于等于比较
 * @param a 左操作数（2×f64）
 * @param b 右操作数（2×f64）
 * @return a <= b 位置为全 1，否则全 0
 */
NEFORCE_ALWAYS_INLINE_INLINE vec128d_t cmple_f64(vec128d_t a, vec128d_t b) noexcept {
    vec128d_t result;
    for (int i = 0; i < 2; ++i) {
        lane_set<uint64_t>(result, i,
                           (lane_get<double>(a, i) <= lane_get<double>(b, i)) ? 0xFFFFFFFFFFFFFFFFULL : 0ULL);
    }
    return result;
}

/** @} */ // SIMD

NEFORCE_END_SCALAR__
NEFORCE_END_SIMD__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_SIMD_COMPARE_SCALAR_HPP__
