#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include "ct_arith.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr auto bigint_max_bytes = 2_KB;
    constexpr size_t max_limbs = bigint_max_bytes.bytes() / 4;
    constexpr size_t max_product_limbs = 2 * max_limbs;

    using limbs = typename bigint::limb_vector;

    void scrub_limbs(limbs& value) noexcept {
        if (value.data() != nullptr && value.capacity() != 0) {
            memory_zero(value.data(), value.capacity() * sizeof(uint32_t));
        }
    }

    // Constant-time mask helpers.
    uint32_t ct_mask(const bool condition) noexcept { return static_cast<uint32_t>(-static_cast<int32_t>(condition)); }

    size_t ct_mask_size(const bool condition) noexcept {
        return static_cast<size_t>(0) - static_cast<size_t>(condition);
    }

    // Plain loops instead of memory_zero/memory_copy: the clang static analyzer cannot see that the
    // memory intrinsics initialize the limbs and reports reads of "garbage" values in the constant-time helpers.
    // The compiler still folds these loops into memset/memcpy.
    void zero_n(uint32_t* value, const size_t count) noexcept {
        for (size_t i = 0; i < count; ++i) {
            value[i] = 0;
        }
    }

    void copy_n(uint32_t* destination, const uint32_t* source, const size_t count) noexcept {
        for (size_t i = 0; i < count; ++i) {
            destination[i] = source[i];
        }
    }

    // Reads a limb with a masked clamped index. A moved-from bigint may have no limbs,
    // which is treated as zero, so an out-of-range index never dereferences the data pointer.
    uint32_t ct_limb(const limbs& value, const size_t index) noexcept {
        const size_t size = value.size();
        const uint32_t mask = ct_mask(index < size);
        if (size == 0) {
            return 0;
        }
        const size_t clamped = index & static_cast<size_t>(mask);
        return value.data()[clamped] & mask;
    }

    void load_padded(uint32_t* destination, const size_t width, const limbs& source) noexcept {
        const size_t size = source.size();
        if (size == 0) {
            for (size_t i = 0; i < width; ++i) {
                destination[i] = 0;
            }
            return;
        }
        const uint32_t* data = source.data();
        for (size_t i = 0; i < width; ++i) {
            const uint32_t mask = ct_mask(i < size);
            const size_t index = i & static_cast<size_t>(mask);
            destination[i] = data[index] & mask;
        }
    }

    bool limbs_is_zero(const limbs& value) noexcept {
        uint32_t combined = 0;
        for (size_t i = 0; i < value.size(); ++i) {
            combined |= value[i];
        }
        return combined == 0;
    }

    uint32_t ct_add_n(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const size_t count) noexcept {
        uint64_t carry = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint64_t sum = static_cast<uint64_t>(lhs[i]) + rhs[i] + carry;
            result[i] = static_cast<uint32_t>(sum);
            carry = sum >> 32;
        }
        return static_cast<uint32_t>(carry);
    }

    uint32_t ct_sub_n(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const size_t count) noexcept {
        uint64_t borrow = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint64_t difference = static_cast<uint64_t>(lhs[i]) - rhs[i] - borrow;
            result[i] = static_cast<uint32_t>(difference);
            borrow = (difference >> 63) & 1U;
        }
        return static_cast<uint32_t>(borrow);
    }

    uint32_t ct_nonzero_n(const uint32_t* value, const size_t count) noexcept {
        uint32_t combined = 0;
        for (size_t i = 0; i < count; ++i) {
            combined |= value[i];
        }
        return (combined | (0U - combined)) >> 31;
    }

    uint32_t ct_is_one_n(const uint32_t* value, const size_t count) noexcept {
        uint32_t high = 0;
        for (size_t i = 1; i < count; ++i) {
            high |= value[i];
        }
        return ct_mask(high == 0) & ct_mask(value[0] == 1);
    }

    void ct_select_n(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const uint32_t mask,
                     const size_t count) noexcept {
        const uint32_t opaque_mask = inner::ct_opaque_mask(mask);
        for (size_t i = 0; i < count; ++i) {
            result[i] = (lhs[i] & ~opaque_mask) | (rhs[i] & opaque_mask);
        }
    }

    void ct_cond_sub_high(uint32_t* result, const uint32_t* value, const uint32_t* modulus,
                          const size_t count) noexcept {
        uint32_t difference[max_limbs + 1];
        uint32_t padded_modulus[max_limbs + 1];
        zero_n(padded_modulus, count + 1);
        copy_n(padded_modulus, modulus, count);
        const uint32_t borrow = ct_sub_n(difference, value, padded_modulus, count + 1);
        ct_select_n(result, value, difference, ct_mask(borrow == 0), count + 1);
    }

    void ct_mul_n(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const size_t count) noexcept {
        zero_n(result, 2 * count);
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

    void ct_mul_widths(uint32_t* result, const uint32_t* lhs, const size_t lhs_width, const uint32_t* rhs,
                       const size_t rhs_width) noexcept {
        const size_t total = lhs_width + rhs_width;
        zero_n(result, total);
        for (size_t i = 0; i < lhs_width; ++i) {
            uint64_t carry = 0;
            for (size_t j = 0; j < rhs_width; ++j) {
                const uint64_t current =
                        static_cast<uint64_t>(result[i + j]) + static_cast<uint64_t>(lhs[i]) * rhs[j] + carry;
                result[i + j] = static_cast<uint32_t>(current);
                carry = current >> 32;
            }
            for (size_t k = i + rhs_width; k < total; ++k) {
                const uint64_t current = static_cast<uint64_t>(result[k]) + carry;
                result[k] = static_cast<uint32_t>(current);
                carry = current >> 32;
            }
        }
    }

    uint32_t inverse_mod_2_32(const uint32_t value) noexcept {
        uint32_t x = 1;
        for (int i = 0; i < 6; ++i) {
            x *= 2U - value * x;
        }
        return x;
    }

    void montgomery_mul_n(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs, const uint32_t* modulus,
                          const uint32_t n0, const size_t count) noexcept {
        uint32_t temporary[2 * max_limbs + 1];
        zero_n(temporary, 2 * count + 1);
        ct_mul_n(temporary, lhs, rhs, count);
        for (size_t i = 0; i < count; ++i) {
            const uint32_t factor = temporary[i] * n0;
            uint64_t carry = 0;
            for (size_t j = 0; j < count; ++j) {
                const uint64_t current =
                        static_cast<uint64_t>(temporary[i + j]) + static_cast<uint64_t>(factor) * modulus[j] + carry;
                temporary[i + j] = static_cast<uint32_t>(current);
                carry = current >> 32;
            }
            for (size_t k = i + count; k <= 2 * count; ++k) {
                const uint64_t current = static_cast<uint64_t>(temporary[k]) + carry;
                temporary[k] = static_cast<uint32_t>(current);
                carry = current >> 32;
            }
        }
        uint32_t conditional[max_limbs + 1];
        ct_cond_sub_high(conditional, temporary + count, modulus, count);
        copy_n(result, conditional, count);
    }

    struct montgomery_entry {
        size_t width = 0;
        limbs modulus_value;
        limbs r2;
        limbs one_mont;
        uint32_t n0 = 0;
        bool valid = false;
    };

    constexpr size_t montgomery_cache_size = 8;
    thread_local montgomery_entry montgomery_cache[montgomery_cache_size];
    thread_local size_t montgomery_cache_cursor = 0;

    void compute_r2(uint32_t* result, const uint32_t* modulus, const size_t count) noexcept {
        uint32_t value[max_limbs + 1];
        zero_n(value, count + 1);
        value[0] = 1;
        const size_t doublings = 64 * count;
        for (size_t step = 0; step < doublings; ++step) {
            uint32_t carry = 0;
            for (size_t i = 0; i < count; ++i) {
                const uint32_t next_carry = value[i] >> 31;
                value[i] = (value[i] << 1) | carry;
                carry = next_carry;
            }
            value[count] = carry;
            ct_cond_sub_high(value, value, modulus, count);
        }
        copy_n(result, value, count);
    }

    // The modulus and its width/parity are public inputs per the class contract;
    // cache lookup branches only on public modulus metadata and limb values of that public modulus.
    const montgomery_entry& montgomery_for(const uint32_t* modulus, const size_t count) {
        const uint32_t* data = modulus;
        for (size_t i = 0; i < montgomery_cache_size; ++i) {
            montgomery_entry& entry = montgomery_cache[i];
            if (!entry.valid || entry.width != count || entry.modulus_value.size() != count) {
                continue;
            }
            bool equal = true;
            for (size_t j = 0; j < count; ++j) {
                if (entry.modulus_value[j] != data[j]) {
                    equal = false;
                    break;
                }
            }
            if (equal) {
                return entry;
            }
        }
        montgomery_entry& entry = montgomery_cache[montgomery_cache_cursor];
        montgomery_cache_cursor = (montgomery_cache_cursor + 1) % montgomery_cache_size;
        entry.valid = true;
        entry.width = count;
        entry.n0 = 0U - inverse_mod_2_32(data[0]);
        entry.modulus_value.resize(count);
        copy_n(entry.modulus_value.data(), data, count);
        entry.r2.resize(count);
        compute_r2(entry.r2.data(), data, count);
        entry.one_mont.resize(count);
        uint32_t one[max_limbs];
        zero_n(one, count);
        one[0] = 1;
        montgomery_mul_n(entry.one_mont.data(), one, entry.r2.data(), data, entry.n0, count);
        return entry;
    }

    void div_remainder_fixed(uint32_t* remainder, const uint32_t* dividend, const size_t width, const uint32_t* modulus,
                             const size_t count) noexcept {
        uint32_t current[max_limbs + 1];
        zero_n(current, count + 1);
        for (size_t bit = 32 * width; bit-- > 0;) {
            uint32_t carry = 0;
            for (size_t i = 0; i < count; ++i) {
                // NOLINTNEXTLINE(clang-analyzer-core.UndefinedBinaryOperatorResult)
                const uint32_t next_carry = current[i] >> 31;
                current[i] = (current[i] << 1) | carry;
                carry = next_carry;
            }
            current[count] = carry;
            current[0] |= (dividend[bit / 32] >> (bit % 32)) & 1U;
            ct_cond_sub_high(current, current, modulus, count);
        }
        copy_n(remainder, current, count);
    }

    void reduce_mod_limbs(uint32_t* result, const limbs& value, const uint32_t* modulus, const size_t count) {
        const size_t width = value.size();
        if (width == 0) {
            zero_n(result, count);
            return;
        }
        // For an odd public modulus, one Montgomery reduction computes value mod modulus without
        // branching on the secret value; wider values use the fixed-width division reduction.
        if (width <= count && (modulus[0] & 1U) != 0) {
            const montgomery_entry& entry = montgomery_for(modulus, count);
            uint32_t padded[max_limbs];
            load_padded(padded, count, value);
            montgomery_mul_n(result, padded, entry.one_mont.data(), modulus, entry.n0, count);
            return;
        }
        div_remainder_fixed(result, value.data(), width, modulus, count);
    }

    void div_mod_fixed(uint32_t* quotient, uint32_t* remainder, const uint32_t* dividend, const size_t dividend_width,
                       const uint32_t* divisor, const size_t count) noexcept {
        zero_n(quotient, max_limbs);
        uint32_t current[max_limbs + 1];
        zero_n(current, count + 1);
        uint32_t padded_divisor[max_limbs + 1];
        zero_n(padded_divisor, count + 1);
        copy_n(padded_divisor, divisor, count);
        for (size_t bit = 32 * dividend_width; bit-- > 0;) {
            uint32_t carry = 0;
            for (size_t i = 0; i < count; ++i) {
                const uint32_t next_carry = current[i] >> 31;
                current[i] = (current[i] << 1) | carry;
                carry = next_carry;
            }
            current[count] = carry;
            current[0] |= (dividend[bit / 32] >> (bit % 32)) & 1U;
            uint32_t difference[max_limbs + 1];
            const uint32_t borrow = ct_sub_n(difference, current, padded_divisor, count + 1);
            const uint32_t use = ct_mask(borrow == 0);
            ct_select_n(current, current, difference, use, count + 1);
            uint32_t quotient_carry = use & 1U;
            for (size_t j = 0; j < dividend_width; ++j) {
                const uint32_t next = quotient[j] >> 31;
                quotient[j] = (quotient[j] << 1) | quotient_carry;
                quotient_carry = next;
            }
        }
        copy_n(remainder, current, count);
    }

    void ct_shift_right_active(uint32_t* value, const size_t count, const uint32_t active) noexcept {
        uint32_t shifted[max_limbs];
        uint32_t carry = 0;
        for (size_t i = count; i-- > 0;) {
            const uint32_t next_carry = value[i] & 1U;
            shifted[i] = (value[i] >> 1) | (carry << 31);
            carry = next_carry;
        }
        ct_select_n(value, value, shifted, ct_mask(active != 0), count);
    }

    void ct_halve_mod(uint32_t* value, const uint32_t* modulus, const size_t count, const uint32_t active) noexcept {
        const uint32_t add_mask = inner::ct_opaque_mask(ct_mask(((value[0] & 1U) & active) != 0));
        uint32_t sum[max_limbs + 1];
        zero_n(sum, count + 1);
        uint64_t carry = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint64_t current = static_cast<uint64_t>(value[i]) + (modulus[i] & add_mask) + carry;
            sum[i] = static_cast<uint32_t>(current);
            carry = current >> 32;
        }
        sum[count] = static_cast<uint32_t>(carry);
        uint32_t shifted[max_limbs];
        for (size_t i = 0; i < count; ++i) {
            shifted[i] = (sum[i] >> 1) | (sum[i + 1] << 31);
        }
        ct_select_n(value, value, shifted, ct_mask(active != 0), count);
    }

    void ct_subtract_modifier(uint32_t* lhs, const uint32_t* rhs, const uint32_t* modulus, const size_t count,
                              const uint32_t active) noexcept {
        uint32_t difference[max_limbs];
        const uint32_t borrow = ct_sub_n(difference, lhs, rhs, count);
        uint32_t addend[max_limbs];
        const uint32_t add_mask = inner::ct_opaque_mask(ct_mask(borrow != 0) & ct_mask(active != 0));
        for (size_t i = 0; i < count; ++i) {
            addend[i] = modulus[i] & add_mask;
        }
        ct_add_n(difference, difference, addend, count);
        ct_select_n(lhs, lhs, difference, ct_mask(active != 0), count);
    }

    uint32_t ct_inverse_odd_fixed(uint32_t* result, const uint32_t* value, const uint32_t* modulus,
                                  const size_t count) noexcept {
        if (count == 0) {
            return 0;
        }
        uint32_t u[max_limbs];
        uint32_t v[max_limbs];
        uint32_t x1[max_limbs];
        uint32_t x2[max_limbs];
        copy_n(u, modulus, count);
        copy_n(v, value, count);
        zero_n(x1, count);
        zero_n(x2, count);
        x2[0] = 1;
        const size_t rounds = static_cast<size_t>(4) * static_cast<size_t>(32) * count + static_cast<size_t>(16);
        for (size_t round = 0; round < rounds; ++round) {
            const uint32_t u_nonzero = ct_nonzero_n(u, count);
            const uint32_t v_nonzero = ct_nonzero_n(v, count);
            const uint32_t u_odd = u[0] & 1U;
            const uint32_t v_odd = v[0] & 1U;
            const uint32_t do_u = (u_odd ^ 1U) & u_nonzero;
            const uint32_t do_v = (u_odd | (u_nonzero ^ 1U)) & (v_odd ^ 1U) & v_nonzero;
            ct_halve_mod(x1, modulus, count, do_u);
            ct_halve_mod(x2, modulus, count, do_v);
            ct_shift_right_active(u, count, do_u);
            ct_shift_right_active(v, count, do_v);
            const uint32_t neither = (do_u | do_v) ^ 1U;
            uint32_t difference_uv[max_limbs];
            uint32_t difference_vu[max_limbs];
            const uint32_t borrow_uv = ct_sub_n(difference_uv, u, v, count);
            const uint32_t borrow_vu = ct_sub_n(difference_vu, v, u, count);
            const uint32_t subtract_u = neither & (borrow_uv ^ 1U);
            const uint32_t subtract_v = neither & borrow_uv;
            ct_select_n(u, u, difference_uv, ct_mask(subtract_u != 0), count);
            ct_select_n(v, v, difference_vu, ct_mask(subtract_v != 0), count);
            ct_subtract_modifier(x1, x2, modulus, count, subtract_u);
            ct_subtract_modifier(x2, x1, modulus, count, subtract_v);
        }
        const uint32_t u_is_one = ct_is_one_n(u, count);
        const uint32_t v_is_one = ct_is_one_n(v, count);
        ct_select_n(result, x2, x1, ct_mask((u_is_one & 1U) != 0), count);
        return (u_is_one | v_is_one) & 1U;
    }

    size_t ct_trailing_zero_bits(const uint32_t* value, const size_t count) noexcept {
        size_t first = 0;
        uint32_t limb = 0;
        uint32_t found = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint32_t candidate = value[i];
            const uint32_t nonzero = ct_nonzero_n(&candidate, 1);
            const uint32_t take = nonzero & (found ^ 1U);
            const uint32_t mask = ct_mask(take != 0);
            const size_t index_mask = ct_mask_size(take != 0);
            first = (first & ~index_mask) | (i & index_mask);
            limb = (limb & ~mask) | (candidate & mask);
            found |= nonzero;
        }
        uint32_t trailing = 32;
        uint32_t found_bit = 0;
        for (uint32_t bit = 0; bit < 32; ++bit) {
            const uint32_t set = ((limb >> bit) & 1U) & (found_bit ^ 1U);
            const uint32_t mask = ct_mask(set != 0);
            trailing = (trailing & ~mask) | (bit & mask);
            found_bit |= set;
        }
        return 32 * first + trailing;
    }

    void ct_mask_high_bits(uint32_t* value, const size_t count, const size_t bits) noexcept {
        const size_t width = (bits + 31) / 32;
        for (size_t i = width; i < count; ++i) {
            value[i] = 0;
        }
        if (bits % 32 != 0 && width <= count) {
            value[width - 1] &= (static_cast<uint32_t>(1) << (bits % 32)) - 1U;
        }
    }

    void ct_shift_right(uint32_t* result, const uint32_t* value, const size_t count, const size_t bits) noexcept {
        const size_t words = bits / 32;
        const size_t offset = bits % 32;
        for (size_t i = 0; i < count; ++i) {
            const size_t source = i + words;
            uint32_t current = source < count ? value[source] >> offset : 0;
            if (offset != 0 && source + 1 < count) {
                current |= value[source + 1] << (32 - offset);
            }
            result[i] = current;
        }
    }

    void ct_newton_inverse(uint32_t* result, const uint32_t* value, const size_t bits, const size_t count) noexcept {
        uint32_t product[2 * max_limbs];
        uint32_t adjusted[max_limbs];
        zero_n(result, count);
        result[0] = inverse_mod_2_32(value[0]);
        size_t have = 32;
        while (have < bits) {
            const size_t next = have * 2 < bits ? have * 2 : bits;
            ct_mul_n(product, value, result, count);
            zero_n(adjusted, count);
            adjusted[0] = 2;
            ct_sub_n(adjusted, adjusted, product, count);
            ct_mul_n(product, result, adjusted, count);
            copy_n(result, product, count);
            ct_mask_high_bits(result, count, next);
            have = next;
        }
        ct_mask_high_bits(result, count, bits);
    }

    uint32_t ct_inverse_even_fixed(uint32_t* result, const uint32_t* value, const uint32_t* modulus,
                                   const size_t count) noexcept {
        if (count == 0) {
            return 0;
        }
        const size_t zeros = ct_trailing_zero_bits(modulus, count);
        if (zeros == 0) {
            return 0;
        }
        const uint32_t value_odd = value[0] & 1U;
        uint32_t odd_part[max_limbs];
        ct_shift_right(odd_part, modulus, count, zeros);
        uint32_t inverse_odd[max_limbs];
        zero_n(inverse_odd, count);
        uint32_t dividend[max_limbs];
        copy_n(dividend, value, count);
        uint32_t reduced[max_limbs];
        div_remainder_fixed(reduced, dividend, count, odd_part, count);
        const uint32_t odd_is_one = ct_is_one_n(odd_part, count);
        const uint32_t odd_ok = ct_inverse_odd_fixed(inverse_odd, reduced, odd_part, count);
        for (size_t i = 0; i < count; ++i) {
            inverse_odd[i] &= ~odd_is_one;
        }
        const uint32_t odd_invertible = (odd_is_one & 1U) | odd_ok;
        uint32_t inverse_two[max_limbs];
        ct_newton_inverse(inverse_two, value, zeros, count);
        uint32_t inverse_odd_two[max_limbs];
        zero_n(inverse_odd_two, count);
        ct_newton_inverse(inverse_odd_two, odd_part, zeros, count);
        uint32_t difference[max_limbs];
        ct_sub_n(difference, inverse_two, inverse_odd, count);
        uint32_t product[2 * max_limbs];
        ct_mul_n(product, difference, inverse_odd_two, count);
        uint32_t multiplier[max_limbs];
        copy_n(multiplier, product, count);
        ct_mask_high_bits(multiplier, count, zeros);
        ct_mul_n(product, odd_part, multiplier, count);
        uint32_t sum[max_limbs + 1];
        zero_n(sum, count + 1);
        uint64_t carry = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint64_t current = static_cast<uint64_t>(product[i]) + inverse_odd[i] + carry;
            sum[i] = static_cast<uint32_t>(current);
            carry = current >> 32;
        }
        sum[count] = static_cast<uint32_t>(carry);
        ct_cond_sub_high(sum, sum, modulus, count);
        copy_n(result, sum, count);
        return value_odd & odd_invertible;
    }
} // namespace


bigint::bigint() :
limbs_(1, 0) {}

bigint::bigint(const uint64_t value) {
    limbs_.push_back(static_cast<uint32_t>(value & 0xFFFFFFFFU));
    limbs_.push_back(static_cast<uint32_t>(value >> 32));
}

bigint::bigint(limb_vector limbs) :
limbs_(move(limbs)) {
    if (limbs_.empty()) {
        limbs_.push_back(0);
    }
}

bigint::bigint(const bigint& other) = default;

bigint::bigint(bigint&& other) noexcept :
limbs_(move(other.limbs_)) {
    other.limbs_.clear();
}

bigint& bigint::operator=(const bigint& other) {
    if (this != &other) {
        scrub_limbs(limbs_);
        limbs_ = other.limbs_;
    }
    return *this;
}

bigint& bigint::operator=(bigint&& other) noexcept {
    if (this != &other) {
        scrub_limbs(limbs_);
        limbs_ = move(other.limbs_);
        other.limbs_.clear();
    }
    return *this;
}

bigint::~bigint() { scrub_limbs(limbs_); }

void bigint::clear() {
    scrub_limbs(limbs_);
    limbs_.clear();
    limbs_.push_back(0);
}

bigint bigint::from_fixed(const uint32_t* source, const size_t width) {
    const size_t fixed_width = width == 0 ? 1 : width;
    limb_vector value(fixed_width, 0);
    copy_n(value.data(), source, fixed_width);
    return bigint(move(value));
}

void bigint::assign_fixed(const uint32_t* source, const size_t width) {
    const size_t fixed_width = width == 0 ? 1 : width;
    limb_vector value(fixed_width, 0);
    copy_n(value.data(), source, fixed_width);
    limbs_ = move(value);
}

bigint bigint::from_bytes(const const_byte_view data, const bool big_endian) {
    if (data.size() > bigint_max_bytes.bytes()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint input exceeds 16384 bits"));
    }
    const size_t width = data.empty() ? 1 : (data.size() + 3) / 4;
    limb_vector value(width, 0);
    for (size_t i = 0; i < data.size(); ++i) {
        const byte_t current = data[big_endian ? data.size() - 1 - i : i];
        value[i / 4] |= static_cast<uint32_t>(current) << (8 * (i % 4));
    }
    return bigint(move(value));
}

byte_vector bigint::to_bytes(const size_t length, const bool big_endian) const {
    const auto bits = bit_length();
    const auto bytes = (bits + 7) / 8;
    const auto needed = bytes | static_cast<size_t>(bytes == 0);
    auto target = length;
    if (target == 0) {
        target = needed;
    }
    if (target < needed) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint byte length is too small"));
    }
    if (target > bigint_max_bytes.bytes()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint output exceeds 16384 bits"));
    }
    return to_fixed_bytes(target, big_endian);
}

byte_vector bigint::to_fixed_bytes(const size_t length, const bool big_endian) const {
    if (length == 0 || length > bigint_max_bytes.bytes()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint fixed output length is out of range"));
    }
    byte_vector result(length, 0);
    for (size_t index = 0; index < length; ++index) {
        const auto position = big_endian ? length - 1 - index : index;
        const auto limb = ct_limb(limbs_, position / 4);
        result[index] = static_cast<byte_t>((limb >> (8 * (position % 4))) & 0xFFU);
    }
    return result;
}

bool bigint::is_zero() const noexcept { return limbs_is_zero(limbs_); }

bool bigint::is_odd() const noexcept {
    const uint32_t low = limbs_.empty() ? 0 : limbs_[0];
    return (low & 1U) != 0;
}

size_t bigint::bit_length() const noexcept {
    uint32_t top = 0;
    size_t highest_index = 0;
    uint32_t found = 0;
    for (size_t i = limbs_.size(); i-- > 0;) {
        const uint32_t limb = limbs_[i];
        const uint32_t nonzero = ct_nonzero_n(&limb, 1);
        const uint32_t take = nonzero & (found ^ 1U);
        const uint32_t mask = ct_mask(take != 0);
        const size_t index_mask = ct_mask_size(take != 0);
        top = (top & ~mask) | (limb & mask);
        highest_index = (highest_index & ~index_mask) | (i & index_mask);
        found |= nonzero;
    }
    uint32_t bits = 0;
    for (uint32_t bit = 0; bit < 32; ++bit) {
        const uint32_t mask = ct_mask(((top >> bit) & 1U) != 0);
        bits = (bits & ~mask) | ((bit + 1) & mask);
    }
    return 32 * highest_index + bits;
}

bool bigint::bit(const size_t index) const noexcept {
    const auto limb_index = index / 32;
    const auto bit_index = static_cast<uint32_t>(index % 32);
    uint32_t selected = 0;
    for (size_t i = 0; i < limbs_.size(); ++i) {
        const uint32_t mask = ct_mask(i == limb_index);
        selected |= limbs_[i] & mask;
    }
    uint32_t result = 0;
    for (uint32_t bit_value = 0; bit_value < 32; ++bit_value) {
        const uint32_t mask = ct_mask(bit_value == bit_index);
        result |= ((selected >> bit_value) & 1U) & mask;
    }
    return result != 0;
}

int bigint::compare(const bigint& other) const noexcept {
    const size_t lhs_width = limbs_.size();
    const size_t rhs_width = other.limbs_.size();
    const size_t width = lhs_width > rhs_width ? lhs_width : rhs_width;
    uint32_t greater = 0;
    uint32_t less = 0;
    for (size_t i = width; i-- > 0;) {
        const auto lhs = ct_limb(limbs_, i);
        const auto rhs = ct_limb(other.limbs_, i);
        const auto undecided = (greater | less) ^ 1U;
        greater |= static_cast<uint32_t>(lhs > rhs) & undecided;
        less |= static_cast<uint32_t>(lhs < rhs) & undecided;
    }
    return static_cast<int>(greater) - static_cast<int>(less);
}

bigint bigint::add(const bigint& other) const {
    const size_t lhs_width = limbs_.size();
    const size_t rhs_width = other.limbs_.size();
    const size_t operand_width = lhs_width > rhs_width ? lhs_width : rhs_width;
    const size_t work_width = operand_width == 0 ? 1 : operand_width;
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t sum[max_limbs + 1];
    load_padded(lhs, work_width, limbs_);
    load_padded(rhs, work_width, other.limbs_);
    const uint32_t carry = ct_add_n(sum, lhs, rhs, work_width);
    sum[work_width] = carry;
    if (work_width >= max_limbs && carry != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
    }
    const size_t result_width = work_width < max_limbs ? work_width + 1 : max_limbs;
    return from_fixed(sum, result_width);
}

bigint bigint::sub(const bigint& other) const {
    const size_t lhs_width = limbs_.size();
    const size_t rhs_width = other.limbs_.size();
    const size_t operand_width = lhs_width > rhs_width ? lhs_width : rhs_width;
    const size_t work_width = operand_width == 0 ? 1 : operand_width;
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t difference[max_limbs];
    load_padded(lhs, work_width, limbs_);
    load_padded(rhs, work_width, other.limbs_);
    const uint32_t borrow = ct_sub_n(difference, lhs, rhs, work_width);
    if (borrow != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint subtraction underflow"));
    }
    return from_fixed(difference, work_width);
}

bigint bigint::sub_no_underflow_check(const bigint& other) const {
    const size_t lhs_width = limbs_.size();
    const size_t rhs_width = other.limbs_.size();
    const size_t operand_width = lhs_width > rhs_width ? lhs_width : rhs_width;
    const size_t work_width = operand_width == 0 ? 1 : operand_width;
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t difference[max_limbs];
    load_padded(lhs, work_width, limbs_);
    load_padded(rhs, work_width, other.limbs_);
    static_cast<void>(ct_sub_n(difference, lhs, rhs, work_width));
    return from_fixed(difference, work_width);
}

bigint bigint::mul(const bigint& other) const {
    const size_t lhs_width = limbs_.empty() ? 1 : limbs_.size();
    const size_t rhs_width = other.limbs_.empty() ? 1 : other.limbs_.size();
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    load_padded(lhs, lhs_width, limbs_);
    load_padded(rhs, rhs_width, other.limbs_);
    uint32_t product[max_product_limbs];
    ct_mul_widths(product, lhs, lhs_width, rhs, rhs_width);
    const size_t product_width = lhs_width + rhs_width;
    uint32_t overflow = 0;
    for (size_t i = max_limbs; i < product_width; ++i) {
        overflow |= product[i];
    }
    if (overflow != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
    }
    const size_t result_width = product_width < max_limbs ? product_width : max_limbs;
    return from_fixed(product, result_width);
}

bigint bigint::shl(const size_t bits) const {
    if (bits == 0) {
        return *this;
    }
    if (bits > bigint_max_bytes.bytes() * 8) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
    }
    const size_t source_width = limbs_.size();
    const size_t words = bits / 32;
    const size_t offset = bits % 32;
    size_t result_width = max_limbs;
    if (words < max_limbs) {
        const size_t base_width = source_width == 0 ? 1 : source_width;
        const size_t shifted_width = base_width + words;
        const size_t needed = shifted_width + (offset != 0 ? 1 : 0);
        result_width = needed < max_limbs ? needed : max_limbs;
    } else {
        result_width = max_limbs;
    }
    uint32_t output[max_limbs];
    zero_n(output, max_limbs);
    uint32_t overflow = 0;
    for (size_t i = 0; i < source_width; ++i) {
        const uint32_t value = limbs_[i];
        const size_t destination = i + words;
        const uint32_t low = offset == 0 ? value : value << offset;
        const uint32_t high = offset == 0 ? 0 : value >> (32 - offset);
        if (destination < result_width) {
            output[destination] |= low;
        } else {
            overflow |= low;
        }
        if (offset != 0) {
            if (destination + 1 < result_width) {
                output[destination + 1] |= high;
            } else {
                overflow |= high;
            }
        }
    }
    if (overflow != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
    }
    return from_fixed(output, result_width);
}

bigint bigint::shr(const size_t bits) const {
    if (bits == 0) {
        return *this;
    }
    const size_t width = limbs_.size();
    if (width == 0) {
        return bigint();
    }
    uint32_t input[max_limbs];
    uint32_t output[max_limbs];
    const uint32_t* source = limbs_.data();
    for (size_t i = 0; i < width; ++i) {
        input[i] = source[i];
    }
    zero_n(output, width);
    const size_t words = bits / 32;
    const size_t offset = bits % 32;
    if (words < width) {
        for (size_t i = 0; i < width; ++i) {
            const size_t position = i + words;
            const uint32_t low = position < width ? input[position] : 0;
            const uint32_t high = (offset != 0 && position + 1 < width) ? input[position + 1] : 0;
            output[i] = (low >> offset) | (offset != 0 ? high << (32 - offset) : 0);
        }
    }
    return from_fixed(output, width);
}

void bigint::div_mod(const bigint& dividend, const bigint& divisor, bigint& quotient, bigint& remainder) {
    if (limbs_is_zero(divisor.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint division by zero"));
    }
    const size_t dividend_width = dividend.limbs_.size();
    const size_t divisor_width = divisor.limbs_.size();
    uint32_t dividend_fixed[max_limbs];
    uint32_t divisor_fixed[max_limbs];
    uint32_t q[max_limbs];
    uint32_t r[max_limbs];
    zero_n(dividend_fixed, max_limbs);
    zero_n(divisor_fixed, max_limbs);
    for (size_t i = 0; i < dividend_width; ++i) {
        dividend_fixed[i] = dividend.limbs_[i];
    }
    for (size_t i = 0; i < divisor_width; ++i) {
        divisor_fixed[i] = divisor.limbs_[i];
    }
    div_mod_fixed(q, r, dividend_fixed, dividend_width, divisor_fixed, divisor_width);
    quotient = from_fixed(q, dividend_width == 0 ? 1 : dividend_width);
    remainder = from_fixed(r, divisor_width);
}

bigint bigint::mod(const bigint& modulus) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    uint32_t modulus_fixed[max_limbs];
    copy_n(modulus_fixed, modulus.limbs_.data(), count);
    uint32_t remainder[max_limbs];
    reduce_mod_limbs(remainder, limbs_, modulus_fixed, count);
    return from_fixed(remainder, count);
}

bigint bigint::mod_add(const bigint& other, const bigint& modulus) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t modulus_fixed[max_limbs];
    copy_n(modulus_fixed, modulus.limbs_.data(), count);
    reduce_mod_limbs(lhs, limbs_, modulus_fixed, count);
    reduce_mod_limbs(rhs, other.limbs_, modulus_fixed, count);
    uint32_t sum[max_limbs + 1];
    zero_n(sum, count + 1);
    sum[count] = ct_add_n(sum, lhs, rhs, count);
    uint32_t conditional[max_limbs + 1];
    ct_cond_sub_high(conditional, sum, modulus_fixed, count);
    return from_fixed(conditional, count);
}

bigint bigint::mod_sub(const bigint& other, const bigint& modulus) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t modulus_fixed[max_limbs];
    copy_n(modulus_fixed, modulus.limbs_.data(), count);
    reduce_mod_limbs(lhs, limbs_, modulus_fixed, count);
    reduce_mod_limbs(rhs, other.limbs_, modulus_fixed, count);
    uint32_t difference[max_limbs];
    const uint32_t borrow = ct_sub_n(difference, lhs, rhs, count);
    uint32_t addend[max_limbs];
    const uint32_t add_mask = inner::ct_opaque_mask(ct_mask(borrow != 0));
    for (size_t i = 0; i < count; ++i) {
        addend[i] = modulus_fixed[i] & add_mask;
    }
    ct_add_n(difference, difference, addend, count);
    return from_fixed(difference, count);
}

bigint bigint::mod_mul(const bigint& other, const bigint& modulus) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t modulus_fixed[max_limbs];
    copy_n(modulus_fixed, modulus.limbs_.data(), count);
    reduce_mod_limbs(lhs, limbs_, modulus_fixed, count);
    reduce_mod_limbs(rhs, other.limbs_, modulus_fixed, count);
    if (!modulus.is_odd()) {
        uint32_t product[max_product_limbs];
        uint32_t remainder[max_limbs];
        ct_mul_n(product, lhs, rhs, count);
        div_remainder_fixed(remainder, product, 2 * count, modulus_fixed, count);
        return from_fixed(remainder, count);
    }
    const montgomery_entry& entry = montgomery_for(modulus_fixed, count);
    uint32_t r2[max_limbs];
    copy_n(r2, entry.r2.data(), count);
    const uint32_t n0 = entry.n0;
    uint32_t converted[max_limbs];
    uint32_t result[max_limbs];
    montgomery_mul_n(converted, lhs, r2, modulus_fixed, n0, count);
    montgomery_mul_n(result, converted, rhs, modulus_fixed, n0, count);
    return from_fixed(result, count);
}

bigint bigint::mod_exp(const bigint& exponent, const bigint& modulus) const {
    return mod_exp_internal(exponent, modulus, false);
}

bigint bigint::mod_exp_public(const bigint& exponent, const bigint& modulus) const {
    return mod_exp_internal(exponent, modulus, true);
}

bigint bigint::mod_exp_internal(const bigint& exponent, const bigint& modulus, const bool public_exponent) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    uint32_t modulus_fixed[max_limbs];
    copy_n(modulus_fixed, modulus.limbs_.data(), count);
    uint32_t base[max_limbs];
    reduce_mod_limbs(base, limbs_, modulus_fixed, count);
    const size_t modulus_bits = count * 32;
    size_t rounds = 1;
    if (public_exponent) {
        // The public exponent may use a round count derived from its value;
        // secret exponents use the fixed limb-width based round count below.
        const size_t exponent_bits = exponent.bit_length();
        rounds = exponent_bits == 0 ? 1 : exponent_bits;
    } else {
        const size_t exponent_bits = exponent.limbs_.size() * 32;
        const size_t span = modulus_bits > exponent_bits ? modulus_bits : exponent_bits;
        rounds = span + 128;
    }
    const size_t exponent_count = (rounds + 31) / 32;
    uint32_t exponent_fixed[max_limbs + 4];
    zero_n(exponent_fixed, exponent_count);
    load_padded(exponent_fixed, exponent_count, exponent.limbs_);

    if (modulus.is_odd()) {
        const montgomery_entry& entry = montgomery_for(modulus_fixed, count);
        uint32_t r2[max_limbs];
        copy_n(r2, entry.r2.data(), count);
        const uint32_t n0 = entry.n0;
        uint32_t one[max_limbs];
        zero_n(one, count);
        one[0] = 1;
        uint32_t accumulator[max_limbs];
        uint32_t base_mont[max_limbs];
        uint32_t candidate[max_limbs];
        copy_n(accumulator, entry.one_mont.data(), count);
        montgomery_mul_n(base_mont, base, r2, modulus_fixed, n0, count);
        for (size_t bit = rounds; bit-- > 0;) {
            const uint32_t selected = inner::ct_bit_mask(exponent_fixed, bit);
            montgomery_mul_n(accumulator, accumulator, accumulator, modulus_fixed, n0, count);
            montgomery_mul_n(candidate, accumulator, base_mont, modulus_fixed, n0, count);
            ct_select_n(accumulator, accumulator, candidate, selected, count);
        }
        uint32_t result[max_limbs];
        montgomery_mul_n(result, accumulator, one, modulus_fixed, n0, count);
        return from_fixed(result, count);
    }

    uint32_t one[max_limbs];
    zero_n(one, max_limbs);
    one[0] = 1;
    uint32_t initial[max_limbs];
    div_remainder_fixed(initial, one, 1, modulus_fixed, count);
    const bigint reduced_base = from_fixed(base, count);
    bigint result = from_fixed(initial, count);
    for (size_t bit = rounds; bit-- > 0;) {
        result = result.mod_mul(result, modulus);
        bigint candidate = result.mod_mul(reduced_base, modulus);
        result.conditional_assign_mask(candidate, inner::ct_bit_mask(exponent_fixed, bit));
    }
    return result;
}

bigint::secret_modulus_context::~secret_modulus_context() {
    memory_zero(modulus, secret_modulus_capacity);
    memory_zero(r2, secret_modulus_capacity);
    memory_zero(one_mont, secret_modulus_capacity);
    width = 0;
    n0 = 0;
}

bigint::secret_modulus_context bigint::secret_modulus_prepare(const bigint& modulus) noexcept {
    secret_modulus_context context;
    const size_t count = modulus.limbs_.size();
    context.width = count;
    if (count == 0) {
        return context;
    }
    copy_n(context.modulus, modulus.limbs_.data(), count);
    context.n0 = 0U - inverse_mod_2_32(context.modulus[0]);
    compute_r2(context.r2, context.modulus, count);
    uint32_t one[max_limbs];
    zero_n(one, count);
    one[0] = 1;
    montgomery_mul_n(context.one_mont, one, context.r2, context.modulus, context.n0, count);
    return context;
}

// Secret-modulus operations never consult or populate the thread-local public modulus cache.
// The modulus width and parity are fixed by the key and are not tested on the signing path;
// every operation below uses fixed-width loops and mask selection on the secret values.
bigint bigint::mod_exp_secret(const bigint& exponent, const secret_modulus_context& context) const {
    const size_t count = context.width;
    if (count == 0) {
        return bigint();
    }
    uint32_t base[max_limbs];
    div_remainder_fixed(base, limbs_.data(), limbs_.size(), context.modulus, count);
    const size_t modulus_bits = count * 32;
    const size_t exponent_bits = exponent.limbs_.size() * 32;
    const size_t span = modulus_bits > exponent_bits ? modulus_bits : exponent_bits;
    const size_t rounds = span + 128;
    const size_t exponent_count = (rounds + 31) / 32;
    uint32_t exponent_fixed[max_limbs + 4];
    zero_n(exponent_fixed, exponent_count);
    load_padded(exponent_fixed, exponent_count, exponent.limbs_);
    uint32_t one[max_limbs];
    zero_n(one, count);
    one[0] = 1;
    uint32_t accumulator[max_limbs];
    uint32_t base_mont[max_limbs];
    uint32_t candidate[max_limbs];
    copy_n(accumulator, context.one_mont, count);
    montgomery_mul_n(base_mont, base, context.r2, context.modulus, context.n0, count);
    for (size_t bit = rounds; bit-- > 0;) {
        const uint32_t selected = inner::ct_bit_mask(exponent_fixed, bit);
        montgomery_mul_n(accumulator, accumulator, accumulator, context.modulus, context.n0, count);
        montgomery_mul_n(candidate, accumulator, base_mont, context.modulus, context.n0, count);
        ct_select_n(accumulator, accumulator, candidate, selected, count);
    }
    uint32_t result[max_limbs];
    montgomery_mul_n(result, accumulator, one, context.modulus, context.n0, count);
    return from_fixed(result, count);
}

bigint bigint::mod_mul_secret(const bigint& other, const secret_modulus_context& context) const {
    const size_t count = context.width;
    if (count == 0) {
        return bigint();
    }
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t converted[max_limbs];
    uint32_t result[max_limbs];
    div_remainder_fixed(lhs, limbs_.data(), limbs_.size(), context.modulus, count);
    div_remainder_fixed(rhs, other.limbs_.data(), other.limbs_.size(), context.modulus, count);
    montgomery_mul_n(converted, lhs, context.r2, context.modulus, context.n0, count);
    montgomery_mul_n(result, converted, rhs, context.modulus, context.n0, count);
    return from_fixed(result, count);
}

bigint bigint::mod_sub_secret(const bigint& other, const secret_modulus_context& context) const {
    const size_t count = context.width;
    if (count == 0) {
        return bigint();
    }
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t difference[max_limbs];
    uint32_t addend[max_limbs];
    div_remainder_fixed(lhs, limbs_.data(), limbs_.size(), context.modulus, count);
    div_remainder_fixed(rhs, other.limbs_.data(), other.limbs_.size(), context.modulus, count);
    const uint32_t borrow = ct_sub_n(difference, lhs, rhs, count);
    const uint32_t add_mask = inner::ct_opaque_mask(ct_mask(borrow != 0));
    for (size_t i = 0; i < count; ++i) {
        addend[i] = context.modulus[i] & add_mask;
    }
    ct_add_n(difference, difference, addend, count);
    return from_fixed(difference, count);
}

bool bigint::montgomery_cache_contains(const bigint& modulus) noexcept {
    const size_t count = modulus.limbs_.size();
    const uint32_t* data = modulus.limbs_.data();
    for (size_t i = 0; i < montgomery_cache_size; ++i) {
        const montgomery_entry& entry = montgomery_cache[i];
        if (!entry.valid || entry.width != count || entry.modulus_value.size() != count) {
            continue;
        }
        uint32_t different = 0;
        for (size_t j = 0; j < count; ++j) {
            different |= entry.modulus_value[j] ^ data[j];
        }
        if (different == 0) {
            return true;
        }
    }
    return false;
}

optional<bigint> bigint::mod_inverse(const bigint& modulus) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    uint32_t modulus_fixed[max_limbs];
    copy_n(modulus_fixed, modulus.limbs_.data(), count);
    uint32_t value[max_limbs];
    reduce_mod_limbs(value, limbs_, modulus_fixed, count);
    uint32_t result[max_limbs];
    uint32_t invertible = 0;
    if (modulus.is_odd()) {
        invertible = ct_inverse_odd_fixed(result, value, modulus_fixed, count);
    } else {
        invertible = ct_inverse_even_fixed(result, value, modulus_fixed, count);
    }
    const uint32_t modulus_is_one = ct_is_one_n(modulus_fixed, count);
    invertible &= ~modulus_is_one;
    if (invertible == 0) {
        return none;
    }
    return from_fixed(result, count);
}

optional<bigint> bigint::mod_inverse_secret(const bigint& modulus, const bool modulus_is_odd) const {
    const size_t count = modulus.limbs_.size();
    uint32_t modulus_fixed[max_limbs];
    copy_n(modulus_fixed, modulus.limbs_.data(), count);
    uint32_t value[max_limbs];
    div_remainder_fixed(value, limbs_.data(), limbs_.size(), modulus_fixed, count);
    uint32_t result[max_limbs];
    uint32_t invertible = 0;
    if (modulus_is_odd) {
        invertible = ct_inverse_odd_fixed(result, value, modulus_fixed, count);
    } else {
        invertible = ct_inverse_even_fixed(result, value, modulus_fixed, count);
    }
    const uint32_t modulus_is_one = ct_is_one_n(modulus_fixed, count);
    invertible &= ~modulus_is_one;
    if (invertible == 0) {
        return none;
    }
    return from_fixed(result, count);
}

bigint bigint::mod_secret(const bigint& modulus) const {
    const size_t count = modulus.limbs_.size();
    uint32_t modulus_fixed[max_limbs];
    copy_n(modulus_fixed, modulus.limbs_.data(), count);
    uint32_t remainder[max_limbs];
    div_remainder_fixed(remainder, limbs_.data(), limbs_.size(), modulus_fixed, count);
    return from_fixed(remainder, count);
}

void bigint::conditional_assign_mask(const bigint& other, const uint32_t mask) {
    const size_t lhs_width = limbs_.size();
    const size_t rhs_width = other.limbs_.size();
    const size_t width = lhs_width > rhs_width ? lhs_width : rhs_width;
    const size_t result_width = width == 0 ? 1 : width;
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t result[max_limbs];
    load_padded(lhs, result_width, limbs_);
    load_padded(rhs, result_width, other.limbs_);
    ct_select_n(result, lhs, rhs, mask, result_width);
    assign_fixed(result, result_width);
}

void bigint::conditional_assign(const bigint& other, const bool condition) {
    conditional_assign_mask(other, ct_mask(condition));
}

NEFORCE_END_NAMESPACE__
