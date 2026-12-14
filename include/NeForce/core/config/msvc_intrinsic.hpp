#ifndef NEFORCE_CORE_CONFIG_MSVC_INTRINSIC_HPP__
#define NEFORCE_CORE_CONFIG_MSVC_INTRINSIC_HPP__

/**
 * @file msvc_intrinsic.hpp
 * @brief MSVC内部函数替代实现
 *
 * 此文件提供了MSVC编译器内部函数的替代实现，使得这些函数在其他环境也能使用。
 *
 * 主要功能：
 * - 带进位的64位加法
 * - 带借位的64位减法
 * - 64位无符号乘法
 * - 128位无符号除法
 */

#include "NeForce/core/memory/bit.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup MSVCCompilerIntrinsics MSVC内部函数替代实现
 * @brief MSVC编译器内部函数的替代实现
 * @{
 */

/**
 * @brief 带进位的64位无符号加法
 * @param carry_in 进位输入（0或1）
 * @param a 第一个加数
 * @param b 第二个加数
 * @param out 输出结果（低64位）
 * @return 进位输出（0或1）
 *
 * 计算 a + b + carry_in，结果存入out，返回进位标志。
 */
NEFORCE_CONSTEXPR14 uint8_t __addcarry_u64(const uint8_t carry_in, const uint64_t a, const uint64_t b,
                                           uint64_t* out) noexcept {
    const auto a_lo = static_cast<uint32_t>(a);
    const auto a_hi = static_cast<uint32_t>(a >> 32);
    const auto b_lo = static_cast<uint32_t>(b);
    const auto b_hi = static_cast<uint32_t>(b >> 32);

    const uint64_t sum_lo = static_cast<uint64_t>(a_lo) + static_cast<uint64_t>(b_lo) + carry_in;
    const uint64_t sum_hi = static_cast<uint64_t>(a_hi) + static_cast<uint64_t>(b_hi) + (sum_lo >> 32);

    *out = (sum_hi << 32) | (sum_lo & 0xFFFFFFFFULL);
    return static_cast<uint8_t>(sum_hi >> 32);
}

/**
 * @brief 带借位的64位无符号减法
 * @param borrow_in 借位输入（0或1）
 * @param a 被减数
 * @param b 减数
 * @param out 输出结果（低64位）
 * @return 借位输出（0或1）
 *
 * 计算 a - b - borrow_in，结果存入out，返回借位标志。
 */
NEFORCE_CONSTEXPR14 uint8_t __subborrow_u64(const uint8_t borrow_in, const uint64_t a, const uint64_t b,
                                            uint64_t* out) noexcept {
    const auto a_lo = static_cast<uint32_t>(a);
    const auto a_hi = static_cast<uint32_t>(a >> 32);
    const auto b_lo = static_cast<uint32_t>(b);
    const auto b_hi = static_cast<uint32_t>(b >> 32);

    const uint64_t diff_lo = static_cast<uint64_t>(a_lo) - static_cast<uint64_t>(b_lo) - borrow_in;
    const uint64_t borrow_lo = (diff_lo >> 63);

    const uint64_t diff_hi = static_cast<uint64_t>(a_hi) - static_cast<uint64_t>(b_hi) - borrow_lo;
    const uint64_t borrow_hi = (diff_hi >> 63);

    *out = ((diff_hi & 0xFFFFFFFFULL) << 32) | (diff_lo & 0xFFFFFFFFULL);
    return static_cast<uint8_t>(borrow_hi);
}

/**
 * @brief 64位无符号乘法
 * @param a 第一个乘数
 * @param b 第二个乘数
 * @param hi_out 输出结果的高64位
 * @return 结果的低64位
 *
 * 计算 a * b 的128位结果，低64位作为返回值，高64位存入hi_out。
 */
NEFORCE_CONSTEXPR14 uint64_t __umul128(const uint64_t a, const uint64_t b, uint64_t* hi_out) noexcept {
    const auto a_lo = static_cast<uint32_t>(a);
    const auto a_hi = static_cast<uint32_t>(a >> 32);
    const auto b_lo = static_cast<uint32_t>(b);
    const auto b_hi = static_cast<uint32_t>(b >> 32);

    const uint64_t p_ll = static_cast<uint64_t>(a_lo) * b_lo; // [63:0]
    const uint64_t p_lh = static_cast<uint64_t>(a_lo) * b_hi; // [95:32]
    const uint64_t p_hl = static_cast<uint64_t>(a_hi) * b_lo; // [95:32]
    const uint64_t p_hh = static_cast<uint64_t>(a_hi) * b_hi; // [127:64]

    const uint64_t mid = (p_ll >> 32) + (p_lh & 0xFFFFFFFFULL) + (p_hl & 0xFFFFFFFFULL);
    const uint64_t lo = (p_ll & 0xFFFFFFFFULL) | (mid << 32);
    const uint64_t hi = p_hh + (p_lh >> 32) + (p_hl >> 32) + (mid >> 32);

    *hi_out = hi;
    return lo;
}

/**
 * @brief 128位无符号二进制长除法
 * @param dividend_hi 被除数高64位
 * @param dividend_lo 被除数低64位
 * @param divisor 除数（64位，必须非0）
 * @param remainder 输出余数（可为空）
 * @return 商的低64位
 */
NEFORCE_CONSTEXPR14 uint64_t __udiv128(const uint64_t dividend_hi, const uint64_t dividend_lo, const uint64_t divisor,
                                       uint64_t* remainder) noexcept {
    if (dividend_hi == 0) {
        if (remainder != nullptr) {
            *remainder = dividend_lo % divisor;
        }
        return dividend_lo / divisor;
    }

    uint64_t quotient = 0;
    uint64_t rest = dividend_hi < divisor ? dividend_hi : dividend_hi % divisor;
    for (int bit_index = 63; bit_index >= 0; --bit_index) {
        const bool overflow = (rest >> 63) != 0;
        rest = (rest << 1) | ((dividend_lo >> bit_index) & 1U);
        if (overflow || rest >= divisor) {
            rest -= divisor;
            quotient |= static_cast<uint64_t>(1) << bit_index;
        }
    }
    if (remainder != nullptr) {
        *remainder = rest;
    }
    return quotient;
}

/** @} */ // MSVCCompilerIntrinsics

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CONFIG_MSVC_INTRINSIC_HPP__
