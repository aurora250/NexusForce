#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include "ct_arith.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr auto bigint_max_bytes = 2_KB;
    constexpr size_t max_limbs = bigint_max_bytes.bytes() / 4;
    constexpr size_t max_product_limbs = 2 * max_limbs;

    using limbs = typename bigint::limb_vector;

    // Constant-time mask helpers.
    uint32_t ct_mask(const bool condition) noexcept { return static_cast<uint32_t>(-static_cast<int32_t>(condition)); }

    size_t ct_mask_size(const bool condition) noexcept { return static_cast<size_t>(ct_mask(condition)); }

    // Plain loops instead of memory_zero/memory_copy: the clang static analyzer cannot see that the
    // memory intrinsics initialize the limbs and reports reads of "garbage" values in the
    // constant-time helpers. The compiler still folds these loops into memset/memcpy.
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

    // Reads a limb with a masked clamped index. Every live bigint keeps at least one limb,
    // so data()[0] is always a valid read for out-of-range indices.
    uint32_t ct_limb(const limbs& value, const size_t index) noexcept {
        const size_t size = value.size();
        const uint32_t mask = ct_mask(index < size);
        const size_t clamped = index & static_cast<size_t>(mask);
        return value.data()[clamped] & mask;
    }

    void load_padded(uint32_t* destination, const size_t width, const limbs& source) noexcept {
        const size_t size = source.size();
        const uint32_t* data = source.data();
        for (size_t i = 0; i < width; ++i) {
            const uint32_t mask = ct_mask(i < size);
            const size_t index = i & static_cast<size_t>(mask);
            destination[i] = data[index] & mask;
        }
    }

    bool limbs_is_zero(const limbs& value) noexcept {
        return (static_cast<int>(value.size() == 1) & static_cast<int>(value[0] == 0)) != 0;
    }

    // Canonical form: every live value has at least one limb; zero is exactly [0].
    void trim_limbs(limbs& value) {
        const size_t count = value.size();
        size_t trimmed = 1;
        for (size_t i = 1; i < count; ++i) {
            const size_t mask = ct_mask_size(value[i] != 0);
            trimmed = (trimmed & ~mask) | ((i + 1) & mask);
        }
        if (trimmed != count) {
            value.resize(trimmed);
        }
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

    int ct_compare_n(const uint32_t* lhs, const uint32_t* rhs, const size_t count) noexcept {
        uint32_t greater = 0;
        uint32_t less = 0;
        for (size_t i = count; i-- > 0;) {
            const uint32_t undecided = (greater | less) ^ 1U;
            greater |= static_cast<uint32_t>(lhs[i] > rhs[i]) & undecided;
            less |= static_cast<uint32_t>(lhs[i] < rhs[i]) & undecided;
        }
        return static_cast<int>(greater) - static_cast<int>(less);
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
        for (size_t i = 0; i < count; ++i) {
            result[i] = (lhs[i] & ~mask) | (rhs[i] & mask);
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

    const montgomery_entry& montgomery_for(const limbs& modulus, const size_t count) {
        const uint32_t* data = modulus.data();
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
        return entry;
    }

    bool reduce_to_fixed(const limbs& value, const limbs& modulus, const size_t count, uint32_t* result) {
        if (value.size() > count) {
            return false;
        }
        uint32_t lhs[max_limbs];
        uint32_t rhs[max_limbs];
        load_padded(lhs, count, value);
        load_padded(rhs, count, modulus);
        if (ct_compare_n(lhs, rhs, count) >= 0) {
            return false;
        }
        copy_n(result, lhs, count);
        return true;
    }

    void div_remainder_fixed(uint32_t* remainder, const uint32_t* dividend, const size_t width, const uint32_t* modulus,
                             const size_t count) noexcept {
        uint32_t current[max_limbs + 1];
        zero_n(current, count + 1);
        for (size_t bit = 32 * width; bit-- > 0;) {
            uint32_t carry = 0;
            for (size_t i = 0; i < count; ++i) {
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

    void div_mod_fixed(uint32_t* quotient, uint32_t* remainder, const uint32_t* dividend, const uint32_t* divisor,
                       const size_t count) noexcept {
        zero_n(quotient, max_limbs);
        uint32_t current[max_limbs + 1];
        zero_n(current, count + 1);
        for (size_t bit = 32 * max_limbs; bit-- > 0;) {
            uint32_t carry = 0;
            for (size_t i = 0; i < count; ++i) {
                const uint32_t next_carry = current[i] >> 31;
                current[i] = (current[i] << 1) | carry;
                carry = next_carry;
            }
            current[count] = carry;
            current[0] |= (dividend[bit / 32] >> (bit % 32)) & 1U;
            uint32_t difference[max_limbs + 1];
            uint32_t padded_divisor[max_limbs + 1];
            zero_n(padded_divisor, count + 1);
            copy_n(padded_divisor, divisor, count);
            const uint32_t borrow = ct_sub_n(difference, current, padded_divisor, count + 1);
            const uint32_t use = ct_mask(borrow == 0);
            ct_select_n(current, current, difference, use, count + 1);
            uint32_t quotient_carry = use & 1U;
            for (size_t j = 0; j < max_limbs; ++j) {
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
        const uint32_t add_mask = ct_mask(((value[0] & 1U) & active) != 0);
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
        const uint32_t add_mask = ct_mask(borrow != 0) & ct_mask(active != 0);
        for (size_t i = 0; i < count; ++i) {
            addend[i] = modulus[i] & add_mask;
        }
        ct_add_n(difference, difference, addend, count);
        ct_select_n(lhs, lhs, difference, ct_mask(active != 0), count);
    }

    bool ct_inverse_odd_fixed(uint32_t* result, const uint32_t* value, const uint32_t* modulus,
                              const size_t count) noexcept {
        if (count == 0) {
            return false;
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
        return ((u_is_one | v_is_one) & 1U) != 0;
    }

    size_t ct_trailing_zero_bits(const uint32_t* value, const size_t count) noexcept {
        size_t first = 0;
        uint32_t found = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint32_t nonzero = ct_nonzero_n(value + i, 1);
            const uint32_t take = nonzero & (found ^ 1U);
            const size_t mask = ct_mask_size(take != 0);
            first = (first & ~mask) | (i & mask);
            found |= nonzero;
        }
        const uint32_t limb = value[first];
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

    bool ct_inverse_even_fixed(uint32_t* result, const uint32_t* value, const uint32_t* modulus,
                               const size_t count) noexcept {
        if (count == 0) {
            return false;
        }
        if ((value[0] & 1U) == 0) {
            return false;
        }
        const size_t zeros = ct_trailing_zero_bits(modulus, count);
        if (zeros == 0) {
            return false;
        }
        uint32_t odd_part[max_limbs];
        ct_shift_right(odd_part, modulus, count, zeros);
        const uint32_t odd_is_one = ct_is_one_n(odd_part, count);
        uint32_t inverse_odd[max_limbs];
        zero_n(inverse_odd, count);
        if (odd_is_one == 0) {
            uint32_t dividend[max_limbs];
            copy_n(dividend, value, count);
            uint32_t reduced[max_limbs];
            div_remainder_fixed(reduced, dividend, count, odd_part, count);
            if (!ct_inverse_odd_fixed(inverse_odd, reduced, odd_part, count)) {
                return false;
            }
        }
        uint32_t inverse_two[max_limbs];
        ct_newton_inverse(inverse_two, value, zeros, count);
        uint32_t inverse_odd_two[max_limbs];
        zero_n(inverse_odd_two, count);
        if (odd_is_one != 0) {
            inverse_odd_two[0] = 1;
        } else {
            ct_newton_inverse(inverse_odd_two, odd_part, zeros, count);
        }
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
        return true;
    }
} // namespace


bigint::bigint() :
limbs_(1, 0) {}

bigint::bigint(const uint64_t value) {
    if (value == 0) {
        limbs_.resize(1, 0);
        return;
    }
    limbs_.push_back(static_cast<uint32_t>(value & 0xFFFFFFFFU));
    const auto high = static_cast<uint32_t>(value >> 32);
    if (high != 0) {
        limbs_.push_back(high);
    }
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
        if (!limbs_.empty()) {
            memory_zero(limbs_.data(), limbs_.capacity());
        }
        limbs_ = other.limbs_;
    }
    return *this;
}

bigint& bigint::operator=(bigint&& other) noexcept {
    if (this != &other) {
        if (!limbs_.empty()) {
            memory_zero(limbs_.data(), limbs_.capacity());
        }
        limbs_ = move(other.limbs_);
        other.limbs_.clear();
    }
    return *this;
}

bigint::~bigint() {
    if (!limbs_.empty()) {
        memory_zero(limbs_.data(), limbs_.capacity());
    }
}

void bigint::clear() {
    if (!limbs_.empty()) {
        memory_zero(limbs_.data(), limbs_.capacity());
        limbs_.clear();
    }
    limbs_.push_back(0);
}

void bigint::trim() { trim_limbs(limbs_); }

bigint bigint::from_fixed(const uint32_t* source, const size_t width) {
    size_t trimmed = 1;
    for (size_t i = 1; i < width; ++i) {
        const size_t mask = ct_mask_size(source[i] != 0);
        trimmed = (trimmed & ~mask) | ((i + 1) & mask);
    }
    limb_vector value(trimmed, 0);
    uint32_t* data = value.data();
    for (size_t i = 0; i < width; ++i) {
        const auto mask = ct_mask_size(i < trimmed);
        const auto index = i & mask;
        const auto keep = static_cast<uint32_t>(~mask);
        const auto take = static_cast<uint32_t>(mask);
        data[index] = (data[index] & keep) | (source[i] & take);
    }
    return bigint(move(value));
}

void bigint::assign_fixed(const uint32_t* source, const size_t width) {
    size_t trimmed = 1;
    for (size_t i = 1; i < width; ++i) {
        const size_t mask = ct_mask_size(source[i] != 0);
        trimmed = (trimmed & ~mask) | ((i + 1) & mask);
    }
    limb_vector value(trimmed, 0);
    uint32_t* data = value.data();
    for (size_t i = 0; i < width; ++i) {
        const auto mask = ct_mask_size(i < trimmed);
        const auto index = i & mask;
        const auto keep = static_cast<uint32_t>(~mask);
        const auto take = static_cast<uint32_t>(mask);
        data[index] = (data[index] & keep) | (source[i] & take);
    }
    limbs_ = move(value);
}

bigint bigint::from_bytes(const const_byte_view data, const bool big_endian) {
    if (data.size() > bigint_max_bytes.bytes()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint input exceeds 16384 bits"));
    }
    limb_vector value;
    if (data.empty()) {
        value.resize(1, 0);
    } else {
        value.resize((data.size() + 3) / 4, 0);
        for (size_t i = 0; i < data.size(); ++i) {
            const byte_t current = data[big_endian ? data.size() - 1 - i : i];
            value[i / 4] |= static_cast<uint32_t>(current) << (8 * (i % 4));
        }
        trim_limbs(value);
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
    byte_vector result(target, 0);
    for (size_t index = 0; index < target; ++index) {
        const auto position = big_endian ? target - 1 - index : index;
        const auto limb = ct_limb(limbs_, position / 4);
        result[index] = static_cast<byte_t>((limb >> (8 * (position % 4))) & 0xFFU);
    }
    return result;
}

bool bigint::is_zero() const noexcept {
    const size_t size = limbs_.size();
    return (static_cast<int>(size == 1) & static_cast<int>(limbs_[0] == 0)) != 0;
}

bool bigint::is_odd() const noexcept { return (limbs_[0] & 1U) != 0; }

size_t bigint::bit_length() const noexcept {
    const uint32_t top = limbs_.back();
    uint32_t bits = 0;
    for (uint32_t bit = 0; bit < 32; ++bit) {
        const uint32_t mask = ct_mask(((top >> bit) & 1U) != 0);
        bits = (bits & ~mask) | ((bit + 1) & mask);
    }
    return 32 * (limbs_.size() - 1) + bits;
}

bool bigint::bit(const size_t index) const noexcept {
    const auto limb_index = index / 32;
    const auto mask = ct_mask(limb_index < limbs_.size());
    const auto clamped = limb_index & static_cast<size_t>(mask);
    const auto limb = limbs_.data()[clamped];
    return ((((limb >> (index % 32)) & 1U) & mask) != 0);
}

int bigint::compare(const bigint& other) const noexcept {
    uint32_t greater = 0;
    uint32_t less = 0;
    for (size_t i = max_limbs; i-- > 0;) {
        const auto lhs = ct_limb(limbs_, i);
        const auto rhs = ct_limb(other.limbs_, i);
        const auto undecided = (greater | less) ^ 1U;
        greater |= static_cast<uint32_t>(lhs > rhs) & undecided;
        less |= static_cast<uint32_t>(lhs < rhs) & undecided;
    }
    return static_cast<int>(greater) - static_cast<int>(less);
}

bigint bigint::add(const bigint& other) const {
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t sum[max_limbs + 1];
    load_padded(lhs, max_limbs, limbs_);
    load_padded(rhs, max_limbs, other.limbs_);
    const uint32_t carry = ct_add_n(sum, lhs, rhs, max_limbs);
    sum[max_limbs] = carry;
    if (carry != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
    }
    return from_fixed(sum, max_limbs);
}

bigint bigint::sub(const bigint& other) const {
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t difference[max_limbs];
    load_padded(lhs, max_limbs, limbs_);
    load_padded(rhs, max_limbs, other.limbs_);
    if (ct_compare_n(lhs, rhs, max_limbs) < 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint subtraction underflow"));
    }
    ct_sub_n(difference, lhs, rhs, max_limbs);
    return from_fixed(difference, max_limbs);
}

bigint bigint::mul(const bigint& other) const {
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t product[max_product_limbs];
    load_padded(lhs, max_limbs, limbs_);
    load_padded(rhs, max_limbs, other.limbs_);
    ct_mul_n(product, lhs, rhs, max_limbs);
    uint32_t overflow = 0;
    for (size_t i = max_limbs; i < max_product_limbs; ++i) {
        overflow |= product[i];
    }
    if (overflow != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
    }
    return from_fixed(product, max_limbs);
}

bigint bigint::shl(const size_t bits) const {
    if (bits == 0) {
        return *this;
    }
    if (bit_length() + bits > bigint_max_bytes.bytes() * 8) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
    }
    uint32_t input[max_limbs];
    uint32_t output[max_limbs];
    load_padded(input, max_limbs, limbs_);
    zero_n(output, max_limbs);
    const size_t words = bits / 32;
    const size_t offset = bits % 32;
    for (size_t i = 0; i < max_limbs; ++i) {
        const size_t destination = i + words;
        if (destination < max_limbs) {
            output[destination] |= input[i] << offset;
            if (offset != 0 && destination + 1 < max_limbs) {
                output[destination + 1] |= input[i] >> (32 - offset);
            }
        }
    }
    return from_fixed(output, max_limbs);
}

bigint bigint::shr(const size_t bits) const {
    if (bits == 0) {
        return *this;
    }
    uint32_t input[max_limbs];
    uint32_t output[max_limbs];
    load_padded(input, max_limbs, limbs_);
    const size_t words = bits / 32;
    const size_t offset = bits % 32;
    if (words >= max_limbs) {
        return bigint();
    }
    for (size_t i = 0; i < max_limbs; ++i) {
        const size_t source = i + words;
        const uint32_t low = source < max_limbs ? input[source] : 0;
        const uint32_t high = (offset != 0 && source + 1 < max_limbs) ? input[source + 1] : 0;
        output[i] = (low >> offset) | (offset != 0 ? high << (32 - offset) : 0);
    }
    return from_fixed(output, max_limbs);
}

void bigint::div_mod(const bigint& dividend, const bigint& divisor, bigint& quotient, bigint& remainder) {
    if (divisor.limbs_.size() == 1 && divisor.limbs_[0] == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint division by zero"));
    }
    const size_t count = divisor.limbs_.size();
    uint32_t divisor_fixed[max_limbs];
    uint32_t dividend_fixed[max_limbs];
    uint32_t q[max_limbs];
    uint32_t r[max_limbs];
    load_padded(divisor_fixed, count, divisor.limbs_);
    load_padded(dividend_fixed, max_limbs, dividend.limbs_);
    div_mod_fixed(q, r, dividend_fixed, divisor_fixed, count);
    quotient = from_fixed(q, max_limbs);
    remainder = from_fixed(r, count);
}

bigint bigint::mod(const bigint& modulus) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    if (count == 1 && modulus.limbs_[0] == 1) {
        return bigint();
    }
    uint32_t modulus_fixed[max_limbs];
    uint32_t dividend[max_limbs];
    uint32_t remainder[max_limbs];
    load_padded(modulus_fixed, count, modulus.limbs_);
    load_padded(dividend, max_limbs, limbs_);
    div_remainder_fixed(remainder, dividend, max_limbs, modulus_fixed, count);
    return from_fixed(remainder, count);
}

bigint bigint::mod_add(const bigint& other, const bigint& modulus) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    if (count == 1 && modulus.limbs_[0] == 1) {
        return bigint();
    }
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t modulus_fixed[max_limbs];
    load_padded(modulus_fixed, count, modulus.limbs_);
    if (!reduce_to_fixed(limbs_, modulus.limbs_, count, lhs)) {
        const bigint reduced = mod(modulus);
        load_padded(lhs, count, reduced.limbs_);
    }
    if (!reduce_to_fixed(other.limbs_, modulus.limbs_, count, rhs)) {
        const bigint reduced = other.mod(modulus);
        load_padded(rhs, count, reduced.limbs_);
    }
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
    if (count == 1 && modulus.limbs_[0] == 1) {
        return bigint();
    }
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t modulus_fixed[max_limbs];
    load_padded(modulus_fixed, count, modulus.limbs_);
    if (!reduce_to_fixed(limbs_, modulus.limbs_, count, lhs)) {
        const bigint reduced = mod(modulus);
        load_padded(lhs, count, reduced.limbs_);
    }
    if (!reduce_to_fixed(other.limbs_, modulus.limbs_, count, rhs)) {
        const bigint reduced = other.mod(modulus);
        load_padded(rhs, count, reduced.limbs_);
    }
    uint32_t difference[max_limbs];
    const uint32_t borrow = ct_sub_n(difference, lhs, rhs, count);
    uint32_t addend[max_limbs];
    const uint32_t add_mask = ct_mask(borrow != 0);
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
    if (count == 1 && modulus.limbs_[0] == 1) {
        return bigint();
    }
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t modulus_fixed[max_limbs];
    load_padded(modulus_fixed, count, modulus.limbs_);
    if (!reduce_to_fixed(limbs_, modulus.limbs_, count, lhs)) {
        const bigint reduced = mod(modulus);
        load_padded(lhs, count, reduced.limbs_);
    }
    if (!reduce_to_fixed(other.limbs_, modulus.limbs_, count, rhs)) {
        const bigint reduced = other.mod(modulus);
        load_padded(rhs, count, reduced.limbs_);
    }
    if (!modulus.is_odd()) {
        uint32_t product[max_product_limbs];
        uint32_t remainder[max_limbs];
        ct_mul_n(product, lhs, rhs, count);
        div_remainder_fixed(remainder, product, 2 * count, modulus_fixed, count);
        return from_fixed(remainder, count);
    }
    const montgomery_entry& entry = montgomery_for(modulus.limbs_, count);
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
    if (count == 1 && modulus.limbs_[0] == 1) {
        return bigint();
    }
    uint32_t modulus_fixed[max_limbs];
    load_padded(modulus_fixed, count, modulus.limbs_);
    uint32_t base[max_limbs];
    if (!reduce_to_fixed(limbs_, modulus.limbs_, count, base)) {
        const bigint reduced = mod(modulus);
        load_padded(base, count, reduced.limbs_);
    }
    const size_t modulus_bits = count * 32;
    const size_t exponent_bits = exponent.bit_length();
    size_t rounds = modulus_bits + 128;
    if (public_exponent) {
        rounds = exponent_bits == 0 ? 1 : exponent_bits;
    } else if (exponent_bits > rounds) {
        rounds = (exponent_bits + 31) / 32 * 32;
    }
    const size_t exponent_count = (rounds + 31) / 32;
    uint32_t exponent_fixed[max_limbs + 4];
    zero_n(exponent_fixed, exponent_count);
    load_padded(exponent_fixed, exponent_count, exponent.limbs_);

    if (modulus.is_odd()) {
        const montgomery_entry& entry = montgomery_for(modulus.limbs_, count);
        uint32_t r2[max_limbs];
        copy_n(r2, entry.r2.data(), count);
        const uint32_t n0 = entry.n0;
        uint32_t one[max_limbs];
        zero_n(one, count);
        one[0] = 1;
        uint32_t accumulator[max_limbs];
        uint32_t base_mont[max_limbs];
        uint32_t candidate[max_limbs];
        montgomery_mul_n(accumulator, one, r2, modulus_fixed, n0, count);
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

    const bigint reduced_base = from_fixed(base, count);
    bigint result = bigint(1).mod(modulus);
    for (size_t bit = rounds; bit-- > 0;) {
        result = result.mod_mul(result, modulus);
        bigint candidate = result.mod_mul(reduced_base, modulus);
        result.conditional_assign(candidate, inner::ct_bit_mask(exponent_fixed, bit) != 0);
    }
    return result;
}

optional<bigint> bigint::mod_inverse(const bigint& modulus) const {
    if (limbs_is_zero(modulus.limbs_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const size_t count = modulus.limbs_.size();
    if (count == 1 && modulus.limbs_[0] == 1) {
        return none;
    }
    uint32_t modulus_fixed[max_limbs];
    load_padded(modulus_fixed, count, modulus.limbs_);
    uint32_t value[max_limbs];
    if (!reduce_to_fixed(limbs_, modulus.limbs_, count, value)) {
        const bigint reduced = mod(modulus);
        load_padded(value, count, reduced.limbs_);
    }
    uint32_t result[max_limbs];
    if (modulus.is_odd()) {
        if (!ct_inverse_odd_fixed(result, value, modulus_fixed, count)) {
            return none;
        }
    } else {
        if (!ct_inverse_even_fixed(result, value, modulus_fixed, count)) {
            return none;
        }
    }
    return from_fixed(result, count);
}

void bigint::conditional_assign(const bigint& other, const bool condition) {
    uint32_t lhs[max_limbs];
    uint32_t rhs[max_limbs];
    uint32_t result[max_limbs];
    load_padded(lhs, max_limbs, limbs_);
    load_padded(rhs, max_limbs, other.limbs_);
    ct_select_n(result, lhs, rhs, ct_mask(condition), max_limbs);
    assign_fixed(result, max_limbs);
}

NEFORCE_END_NAMESPACE__
