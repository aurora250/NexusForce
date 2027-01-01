#ifndef NEFORCE_CORE_CRYPTO_CT_ARITH_HPP__
#define NEFORCE_CORE_CRYPTO_CT_ARITH_HPP__

/**
 * @file ct_arith.hpp
 * @brief 固定宽度恒定时间算术引擎
 *
 * 用于 NIST 素数曲线的域/标量与点运算。
 *
 * @note 本模块尚未完成形式化验证
 */

#include <NeForce/core/typeinfo/types.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

constexpr size_t ct_max_limbs = 17;


inline uint32_t ct_opaque_mask(const uint32_t mask) noexcept {
    volatile uint32_t opaque = mask;
    return opaque;
}

inline uint32_t ct_mask_of(const bool condition) noexcept {
    return static_cast<uint32_t>(-static_cast<int32_t>(condition));
}

inline void ct_zero(uint32_t* value, const size_t count) noexcept {
    for (size_t i = 0; i < count; ++i) {
        value[i] = 0;
    }
}

inline void ct_copy(uint32_t* destination, const uint32_t* source, const size_t count) noexcept {
    for (size_t i = 0; i < count; ++i) {
        destination[i] = source[i];
    }
}

inline uint32_t ct_add(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const size_t count) noexcept {
    uint64_t carry = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint64_t sum = static_cast<uint64_t>(lhs[i]) + rhs[i] + carry;
        result[i] = static_cast<uint32_t>(sum);
        carry = sum >> 32;
    }
    return static_cast<uint32_t>(carry);
}

inline uint32_t ct_sub(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const size_t count) noexcept {
    uint64_t borrow = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint64_t difference = static_cast<uint64_t>(lhs[i]) - rhs[i] - borrow;
        result[i] = static_cast<uint32_t>(difference);
        borrow = (difference >> 63) & 1U;
    }
    return static_cast<uint32_t>(borrow);
}

inline int ct_compare(const uint32_t* lhs, const uint32_t* rhs, const size_t count) noexcept {
    uint32_t greater = 0;
    uint32_t less = 0;
    for (size_t i = count; i-- > 0;) {
        const uint32_t undecided = (greater | less) ^ 1U;
        greater |= static_cast<uint32_t>(lhs[i] > rhs[i]) & undecided;
        less |= static_cast<uint32_t>(lhs[i] < rhs[i]) & undecided;
    }
    return static_cast<int>(greater) - static_cast<int>(less);
}

inline uint32_t ct_nonzero(const uint32_t* value, const size_t count) noexcept {
    uint32_t combined = 0;
    for (size_t i = 0; i < count; ++i) {
        combined |= value[i];
    }
    return (combined | (0U - combined)) >> 31;
}

inline uint32_t ct_bit_mask(const uint32_t* value, const size_t bit) noexcept {
    return ct_mask_of(((value[bit / 32] >> (bit % 32)) & 1U) != 0);
}

inline void ct_select(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const uint32_t mask,
                      const size_t count) noexcept {
    const uint32_t opaque_mask = ct_opaque_mask(mask);
    for (size_t i = 0; i < count; ++i) {
        result[i] = (lhs[i] & ~opaque_mask) | (rhs[i] & opaque_mask);
    }
}

inline void ct_mul(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const size_t count) noexcept {
    ct_zero(result, 2 * count);
    for (size_t i = 0; i < count; ++i) {
        uint64_t carry = 0;
        for (size_t j = 0; j < count; ++j) {
            const uint64_t current =
                    static_cast<uint64_t>(result[i + j]) + static_cast<uint64_t>(lhs[i]) * rhs[j] + carry;
            result[i + j] = static_cast<uint32_t>(current);
            carry = current >> 32;
        }
        for (size_t k = i + count; k < 2 * count; ++k) {
            const uint64_t current = static_cast<uint64_t>(result[k]) + carry;
            result[k] = static_cast<uint32_t>(current);
            carry = current >> 32;
        }
    }
}

inline uint32_t ct_inverse_mod_2_32(const uint32_t value) noexcept {
    uint32_t x = 1;
    for (int i = 0; i < 6; ++i) {
        x *= 2U - value * x;
    }
    return x;
}

/**
 * @struct ct_mont_context
 * @brief 一个素数模数的 Montgomery 上下文
 */
struct ct_mont_context {
    size_t count = 0;
    size_t bits = 0;
    uint32_t n0 = 0;
    uint32_t modulus[ct_max_limbs] = {};
    uint32_t minus_two[ct_max_limbs] = {};
    uint32_t r2[ct_max_limbs] = {};
    uint32_t one_mont[ct_max_limbs] = {};
};

inline void ct_cond_sub_high(uint32_t* result, const uint32_t* value, const uint32_t* modulus,
                             const size_t count) noexcept {
    uint32_t difference[ct_max_limbs + 1];
    uint32_t padded[ct_max_limbs + 1];
    ct_zero(padded, count + 1);
    ct_copy(padded, modulus, count);
    const uint32_t borrow = ct_sub(difference, value, padded, count + 1);
    ct_select(result, value, difference, ct_mask_of(borrow == 0), count + 1);
}

inline void ct_mont_mul(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs,
                        const ct_mont_context& context) noexcept {
    const size_t count = context.count;
    uint32_t temporary[2 * ct_max_limbs + 1];
    ct_zero(temporary, 2 * count + 1);
    ct_mul(temporary, lhs, rhs, count);
    for (size_t i = 0; i < count; ++i) {
        const uint32_t factor = temporary[i] * context.n0;
        uint64_t carry = 0;
        for (size_t j = 0; j < count; ++j) {
            const uint64_t current = static_cast<uint64_t>(temporary[i + j]) +
                                     static_cast<uint64_t>(factor) * context.modulus[j] + carry;
            temporary[i + j] = static_cast<uint32_t>(current);
            carry = current >> 32;
        }
        for (size_t k = i + count; k <= 2 * count; ++k) {
            const uint64_t current = static_cast<uint64_t>(temporary[k]) + carry;
            temporary[k] = static_cast<uint32_t>(current);
            carry = current >> 32;
        }
    }
    uint32_t conditional[ct_max_limbs + 1];
    ct_cond_sub_high(conditional, temporary + count, context.modulus, count);
    ct_copy(result, conditional, count);
}

inline void ct_mont_init(ct_mont_context& context, const uint32_t* modulus, const size_t count,
                         const size_t bits) noexcept {
    context.count = count;
    context.bits = bits;
    ct_copy(context.modulus, modulus, count);
    context.n0 = 0U - ct_inverse_mod_2_32(modulus[0]);
    uint32_t two[ct_max_limbs];
    ct_zero(two, count);
    two[0] = 2;
    ct_sub(context.minus_two, modulus, two, count);
    uint32_t value[ct_max_limbs + 1];
    ct_zero(value, count + 1);
    value[0] = 1;
    for (size_t step = 0; step < 64 * count; ++step) {
        uint32_t carry = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint32_t next_carry = value[i] >> 31;
            value[i] = (value[i] << 1) | carry;
            carry = next_carry;
        }
        value[count] = carry;
        ct_cond_sub_high(value, value, modulus, count);
    }
    ct_copy(context.r2, value, count);
    uint32_t one[ct_max_limbs];
    ct_zero(one, count);
    one[0] = 1;
    ct_mont_mul(context.one_mont, one, context.r2, context);
}

inline void ct_mont_pow(uint32_t* result, const uint32_t* base_mont, const uint32_t* exponent,
                        const ct_mont_context& context) noexcept {
    uint32_t accumulator[ct_max_limbs];
    uint32_t candidate[ct_max_limbs];
    uint32_t base[ct_max_limbs];
    ct_copy(base, base_mont, context.count);
    ct_copy(accumulator, context.one_mont, context.count);
    for (size_t bit = context.bits; bit-- > 0;) {
        ct_mont_mul(accumulator, accumulator, accumulator, context);
        ct_mont_mul(candidate, accumulator, base, context);
        ct_select(accumulator, accumulator, candidate, ct_bit_mask(exponent, bit), context.count);
    }
    ct_copy(result, accumulator, context.count);
}

inline void ct_mod_exp_normal(uint32_t* result, const uint32_t* base_normal, const uint32_t* exponent,
                              const ct_mont_context& context) noexcept {
    uint32_t base_mont[ct_max_limbs];
    uint32_t accumulator[ct_max_limbs];
    uint32_t one[ct_max_limbs];
    ct_zero(one, context.count);
    one[0] = 1;
    ct_mont_mul(base_mont, base_normal, context.r2, context);
    ct_mont_pow(accumulator, base_mont, exponent, context);
    ct_mont_mul(result, accumulator, one, context);
}

inline void ct_mod_inverse_prime(uint32_t* result, const uint32_t* value, const ct_mont_context& context) noexcept {
    ct_mod_exp_normal(result, value, context.minus_two, context);
}

inline void ct_mod_add(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs,
                       const ct_mont_context& context) noexcept {
    const size_t count = context.count;
    uint32_t sum[ct_max_limbs + 1];
    ct_zero(sum, count + 1);
    sum[count] = ct_add(sum, lhs, rhs, count);
    uint32_t conditional[ct_max_limbs + 1];
    ct_cond_sub_high(conditional, sum, context.modulus, count);
    ct_copy(result, conditional, count);
}

inline void ct_mod_sub(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs,
                       const ct_mont_context& context) noexcept {
    const size_t count = context.count;
    uint32_t difference[ct_max_limbs];
    const uint32_t borrow = ct_sub(difference, lhs, rhs, count);
    uint32_t addend[ct_max_limbs];
    const uint32_t mask = ct_opaque_mask(ct_mask_of(borrow != 0));
    for (size_t i = 0; i < count; ++i) {
        addend[i] = context.modulus[i] & mask;
    }
    ct_add(difference, difference, addend, count);
    ct_copy(result, difference, count);
}

inline void ct_reduce_once(uint32_t* result, const uint32_t* value, const ct_mont_context& context) noexcept {
    const size_t count = context.count;
    uint32_t difference[ct_max_limbs];
    const uint32_t borrow = ct_sub(difference, value, context.modulus, count);
    ct_select(result, value, difference, ct_mask_of(borrow == 0), count);
}

inline void ct_from_bytes(uint32_t* value, const size_t count, const byte_t* data, const size_t bytes) noexcept {
    ct_zero(value, count);
    for (size_t i = 0; i < bytes; ++i) {
        const size_t position = bytes - 1 - i;
        const size_t limb = position / 4;
        if (limb < count) {
            value[limb] |= static_cast<uint32_t>(data[i]) << (8 * (position % 4));
        }
    }
}

inline void ct_to_bytes(byte_t* data, const size_t bytes, const uint32_t* value, const size_t count) noexcept {
    for (size_t i = 0; i < bytes; ++i) {
        const size_t position = bytes - 1 - i;
        const size_t limb = position / 4;
        const uint32_t current = limb < count ? value[limb] : 0;
        data[i] = static_cast<byte_t>((current >> (8 * (position % 4))) & 0xFFU);
    }
}

/**
 * @struct ct_point
 * @brief Jacobian 坐标点
 */
struct ct_point {
    uint32_t x[ct_max_limbs] = {};
    uint32_t y[ct_max_limbs] = {};
    uint32_t z[ct_max_limbs] = {};
};

inline void ct_point_identity(ct_point& point) noexcept {
    ct_zero(point.x, ct_max_limbs);
    ct_zero(point.y, ct_max_limbs);
    ct_zero(point.z, ct_max_limbs);
}

inline void ct_point_select(ct_point& result, const ct_point& lhs, const ct_point& rhs, const uint32_t mask,
                            const size_t count) noexcept {
    ct_select(result.x, lhs.x, rhs.x, mask, count);
    ct_select(result.y, lhs.y, rhs.y, mask, count);
    ct_select(result.z, lhs.z, rhs.z, mask, count);
}

inline void ct_point_from_affine(ct_point& point, const uint32_t* x, const uint32_t* y,
                                 const ct_mont_context& field) noexcept {
    ct_mont_mul(point.x, x, field.r2, field);
    ct_mont_mul(point.y, y, field.r2, field);
    ct_copy(point.z, field.one_mont, field.count);
}

inline void ct_point_double(ct_point& result, const ct_point& point, const ct_mont_context& field) noexcept {
    const size_t count = field.count;
    uint32_t delta[ct_max_limbs];
    uint32_t gamma[ct_max_limbs];
    uint32_t beta[ct_max_limbs];
    uint32_t alpha[ct_max_limbs];
    uint32_t alpha3[ct_max_limbs];
    uint32_t beta4[ct_max_limbs];
    uint32_t beta8[ct_max_limbs];
    uint32_t gamma2[ct_max_limbs];
    uint32_t gamma8[ct_max_limbs];
    uint32_t temporary[ct_max_limbs];
    uint32_t x3[ct_max_limbs];
    uint32_t y3[ct_max_limbs];
    uint32_t z3[ct_max_limbs];
    ct_mont_mul(delta, point.z, point.z, field);
    ct_mont_mul(gamma, point.y, point.y, field);
    ct_mont_mul(beta, point.x, gamma, field);
    ct_mod_sub(temporary, point.x, delta, field);
    ct_mod_add(alpha, point.x, delta, field);
    ct_mont_mul(alpha, temporary, alpha, field);
    ct_mod_add(alpha3, alpha, alpha, field);
    ct_mod_add(alpha3, alpha3, alpha, field);
    ct_mod_add(beta4, beta, beta, field);
    ct_mod_add(beta4, beta4, beta4, field);
    ct_mod_add(beta8, beta4, beta4, field);
    ct_mont_mul(x3, alpha3, alpha3, field);
    ct_mod_sub(x3, x3, beta8, field);
    ct_mod_add(temporary, point.y, point.z, field);
    ct_mont_mul(z3, temporary, temporary, field);
    ct_mod_sub(z3, z3, gamma, field);
    ct_mod_sub(z3, z3, delta, field);
    ct_mont_mul(gamma2, gamma, gamma, field);
    ct_mod_add(gamma8, gamma2, gamma2, field);
    ct_mod_add(gamma8, gamma8, gamma8, field);
    ct_mod_add(gamma8, gamma8, gamma8, field);
    ct_mod_sub(temporary, beta4, x3, field);
    ct_mont_mul(temporary, alpha3, temporary, field);
    ct_mod_sub(y3, temporary, gamma8, field);
    ct_copy(result.x, x3, count);
    ct_copy(result.y, y3, count);
    ct_copy(result.z, z3, count);
}

inline void ct_point_add_general(ct_point& result, const ct_point& lhs, const ct_point& rhs,
                                 const ct_mont_context& field, uint32_t* h_zero, uint32_t* r_zero) noexcept {
    const size_t count = field.count;
    uint32_t z1z1[ct_max_limbs];
    uint32_t z2z2[ct_max_limbs];
    uint32_t u1[ct_max_limbs];
    uint32_t u2[ct_max_limbs];
    uint32_t s1[ct_max_limbs];
    uint32_t s2[ct_max_limbs];
    uint32_t h[ct_max_limbs];
    uint32_t r[ct_max_limbs];
    uint32_t hh[ct_max_limbs];
    uint32_t hhh[ct_max_limbs];
    uint32_t v[ct_max_limbs];
    uint32_t temporary[ct_max_limbs];
    uint32_t x3[ct_max_limbs];
    uint32_t y3[ct_max_limbs];
    uint32_t z3[ct_max_limbs];
    ct_mont_mul(z1z1, lhs.z, lhs.z, field);
    ct_mont_mul(z2z2, rhs.z, rhs.z, field);
    ct_mont_mul(u1, lhs.x, z2z2, field);
    ct_mont_mul(u2, rhs.x, z1z1, field);
    ct_mont_mul(temporary, rhs.z, z2z2, field);
    ct_mont_mul(s1, lhs.y, temporary, field);
    ct_mont_mul(temporary, lhs.z, z1z1, field);
    ct_mont_mul(s2, rhs.y, temporary, field);
    ct_mod_sub(h, u2, u1, field);
    ct_mod_sub(r, s2, s1, field);
    if (h_zero != nullptr) {
        *h_zero = ct_nonzero(h, count) ^ 1U;
    }
    if (r_zero != nullptr) {
        *r_zero = ct_nonzero(r, count) ^ 1U;
    }
    ct_mont_mul(hh, h, h, field);
    ct_mont_mul(hhh, hh, h, field);
    ct_mont_mul(v, u1, hh, field);
    ct_mont_mul(temporary, r, r, field);
    ct_mod_sub(x3, temporary, hhh, field);
    ct_mod_add(temporary, v, v, field);
    ct_mod_sub(x3, x3, temporary, field);
    uint32_t s1hhh[ct_max_limbs];
    ct_mont_mul(s1hhh, s1, hhh, field);
    ct_mod_sub(temporary, v, x3, field);
    ct_mont_mul(temporary, r, temporary, field);
    ct_mod_sub(y3, temporary, s1hhh, field);
    ct_mont_mul(z3, lhs.z, rhs.z, field);
    ct_mont_mul(z3, z3, h, field);
    ct_copy(result.x, x3, count);
    ct_copy(result.y, y3, count);
    ct_copy(result.z, z3, count);
}

inline void ct_point_add_complete(ct_point& result, const ct_point& lhs, const ct_point& rhs,
                                  const ct_mont_context& field) noexcept {
    const size_t count = field.count;
    uint32_t h_zero = 0;
    uint32_t r_zero = 0;
    ct_point general;
    ct_point_add_general(general, lhs, rhs, field, &h_zero, &r_zero);
    ct_point doubled;
    ct_point_double(doubled, lhs, field);
    const uint32_t equal_mask =
            ct_mask_of((h_zero & r_zero & ct_nonzero(lhs.z, count) & ct_nonzero(rhs.z, count)) != 0);
    ct_point combined;
    ct_point_select(combined, general, doubled, equal_mask, count);
    ct_point temporary;
    ct_point_select(temporary, combined, rhs, ct_mask_of(ct_nonzero(lhs.z, count) == 0), count);
    ct_point_select(result, temporary, lhs, ct_mask_of(ct_nonzero(rhs.z, count) == 0), count);
}

inline void ct_point_scalar_mul(ct_point& result, const uint32_t* scalar, const ct_point& base, const size_t bits,
                                const ct_mont_context& field) noexcept {
    ct_point accumulator;
    ct_point candidate;
    ct_point_identity(accumulator);
    ct_copy(candidate.x, base.x, field.count);
    ct_copy(candidate.y, base.y, field.count);
    ct_copy(candidate.z, base.z, field.count);
    ct_point doubled0;
    ct_point doubled1;
    ct_point sum;
    ct_point selected;
    for (size_t bit = bits; bit-- > 0;) {
        ct_point_double(doubled0, accumulator, field);
        ct_point_double(doubled1, candidate, field);
        ct_point_add_complete(sum, accumulator, candidate, field);
        const uint32_t mask = ct_bit_mask(scalar, bit);
        ct_point_select(selected, doubled0, sum, mask, field.count);
        ct_copy(accumulator.x, selected.x, field.count);
        ct_copy(accumulator.y, selected.y, field.count);
        ct_copy(accumulator.z, selected.z, field.count);
        ct_point_select(selected, sum, doubled1, mask, field.count);
        ct_copy(candidate.x, selected.x, field.count);
        ct_copy(candidate.y, selected.y, field.count);
        ct_copy(candidate.z, selected.z, field.count);
    }
    ct_copy(result.x, accumulator.x, field.count);
    ct_copy(result.y, accumulator.y, field.count);
    ct_copy(result.z, accumulator.z, field.count);
}

inline void ct_point_to_affine(uint32_t* x, uint32_t* y, const ct_point& point, const ct_mont_context& field) noexcept {
    const size_t count = field.count;
    uint32_t z_inverse[ct_max_limbs];
    uint32_t temporary[ct_max_limbs];
    uint32_t x_mont[ct_max_limbs];
    uint32_t y_mont[ct_max_limbs];
    uint32_t one[ct_max_limbs];
    ct_mont_pow(z_inverse, point.z, field.minus_two, field);
    ct_mont_mul(temporary, z_inverse, z_inverse, field);
    ct_mont_mul(x_mont, point.x, temporary, field);
    ct_mont_mul(temporary, temporary, z_inverse, field);
    ct_mont_mul(y_mont, point.y, temporary, field);
    ct_zero(one, count);
    one[0] = 1;
    ct_mont_mul(x, x_mont, one, field);
    ct_mont_mul(y, y_mont, one, field);
}

/**
 * @struct ct_curve_context
 * @brief 一条 NIST 曲线的固定宽度运算上下文
 */
struct ct_curve_context {
    ct_mont_context field;
    ct_mont_context order;
    size_t field_bytes = 0;
    size_t order_bytes = 0;
    ct_point generator;
    uint32_t curve_b[ct_max_limbs] = {};
};

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_CT_ARITH_HPP__
