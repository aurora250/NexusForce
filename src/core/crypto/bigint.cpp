#include <NeForce/core/crypto/bigint.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t bigint_max_bytes = 2048;

    using limbs = vector<uint32_t>;

    void trim_limbs(limbs& value) noexcept {
        while (!value.empty() && value.back() == 0) {
            value.pop_back();
        }
    }

    int compare_limbs(const limbs& lhs, const limbs& rhs) noexcept {
        if (lhs.size() != rhs.size()) {
            return lhs.size() < rhs.size() ? -1 : 1;
        }
        for (size_t i = lhs.size(); i-- > 0;) {
            if (lhs[i] != rhs[i]) {
                return lhs[i] < rhs[i] ? -1 : 1;
            }
        }
        return 0;
    }

    limbs add_limbs(const limbs& lhs, const limbs& rhs) {
        const size_t count = lhs.size() > rhs.size() ? lhs.size() : rhs.size();
        limbs result(count + 1, 0);
        uint64_t carry = 0;
        for (size_t i = 0; i < count; ++i) {
            uint64_t sum = carry;
            if (i < lhs.size()) {
                sum += lhs[i];
            }
            if (i < rhs.size()) {
                sum += rhs[i];
            }
            result[i] = static_cast<uint32_t>(sum);
            carry = sum >> 32;
        }
        result[count] = static_cast<uint32_t>(carry);
        trim_limbs(result);
        return result;
    }

    limbs sub_limbs(const limbs& lhs, const limbs& rhs) {
        limbs result(lhs.size(), 0);
        int64_t borrow = 0;
        for (size_t i = 0; i < lhs.size(); ++i) {
            int64_t diff = static_cast<int64_t>(lhs[i]) - borrow;
            if (i < rhs.size()) {
                diff -= static_cast<int64_t>(rhs[i]);
            }
            if (diff < 0) {
                diff += static_cast<int64_t>(1) << 32;
                borrow = 1;
            } else {
                borrow = 0;
            }
            result[i] = static_cast<uint32_t>(diff);
        }
        trim_limbs(result);
        return result;
    }

    limbs mul_limbs(const limbs& lhs, const limbs& rhs) {
        if (lhs.empty() || rhs.empty()) {
            return {};
        }
        limbs result(lhs.size() + rhs.size(), 0);
        for (size_t i = 0; i < lhs.size(); ++i) {
            uint64_t carry = 0;
            for (size_t j = 0; j < rhs.size(); ++j) {
                const uint64_t current =
                        static_cast<uint64_t>(result[i + j]) + static_cast<uint64_t>(lhs[i]) * rhs[j] + carry;
                result[i + j] = static_cast<uint32_t>(current);
                carry = current >> 32;
            }
            size_t index = i + rhs.size();
            while (carry != 0 && index < result.size()) {
                const uint64_t current = static_cast<uint64_t>(result[index]) + carry;
                result[index] = static_cast<uint32_t>(current);
                carry = current >> 32;
                ++index;
            }
        }
        trim_limbs(result);
        return result;
    }

    limbs shl_limbs(const limbs& value, const size_t bits) {
        if (value.empty() || bits == 0) {
            return value;
        }
        const size_t words = bits / 32;
        const size_t offset = bits % 32;
        limbs result(value.size() + words + 1, 0);
        for (size_t i = 0; i < value.size(); ++i) {
            result[i + words] |= value[i] << offset;
            if (offset != 0) {
                result[i + words + 1] |= value[i] >> (32 - offset);
            }
        }
        trim_limbs(result);
        return result;
    }

    limbs shr_limbs(const limbs& value, const size_t bits) {
        if (value.empty() || bits == 0) {
            return value;
        }
        const size_t words = bits / 32;
        const size_t offset = bits % 32;
        if (words >= value.size()) {
            return {};
        }
        limbs result(value.size() - words, 0);
        for (size_t i = 0; i < result.size(); ++i) {
            const uint64_t low = static_cast<uint64_t>(value[i + words]) >> offset;
            const uint64_t high = (i + words + 1 < value.size() && offset != 0)
                                          ? static_cast<uint64_t>(value[i + words + 1]) << (32 - offset)
                                          : 0;
            result[i] = static_cast<uint32_t>(low | high);
        }
        trim_limbs(result);
        return result;
    }

    void div_mod_limbs(const limbs& dividend, const limbs& divisor, limbs& quotient, limbs& remainder) {
        if (divisor.empty()) {
            NEFORCE_THROW_EXCEPTION(value_exception("bigint division by zero"));
        }
        if (compare_limbs(dividend, divisor) < 0) {
            quotient.clear();
            remainder = dividend;
            return;
        }
        const size_t n = divisor.size();
        if (n == 1) {
            limbs q(dividend.size(), 0);
            uint64_t rem = 0;
            for (size_t i = dividend.size(); i-- > 0;) {
                const uint64_t current = (rem << 32) | dividend[i];
                q[i] = static_cast<uint32_t>(current / divisor[0]);
                rem = current % divisor[0];
            }
            trim_limbs(q);
            quotient = move(q);
            remainder.clear();
            if (rem != 0) {
                remainder.push_back(static_cast<uint32_t>(rem));
            }
            return;
        }

        uint32_t shift = 0;
        while (((divisor.back() << shift) & 0x80000000U) == 0) {
            ++shift;
        }

        limbs vn = shl_limbs(divisor, shift);
        limbs un = shl_limbs(dividend, shift);
        un.resize(dividend.size() + 1, 0);

        const size_t m = un.size() - n;
        limbs q(m, 0);
        constexpr uint64_t base = static_cast<uint64_t>(1) << 32;

        for (size_t j = m; j-- > 0;) {
            const uint64_t numerator = (static_cast<uint64_t>(un[j + n]) << 32) | un[j + n - 1];
            uint64_t qhat = numerator / vn[n - 1];
            uint64_t rhat = numerator % vn[n - 1];
            while (qhat >= base || qhat * static_cast<uint64_t>(vn[n - 2]) > (rhat << 32) + un[j + n - 2]) {
                --qhat;
                rhat += vn[n - 1];
                if (rhat >= base) {
                    break;
                }
            }

            int64_t borrow = 0;
            for (size_t i = 0; i < n; ++i) {
                const uint64_t product = qhat * static_cast<uint64_t>(vn[i]);
                const int64_t diff =
                        static_cast<int64_t>(un[i + j]) - static_cast<int64_t>(product & 0xFFFFFFFFU) - borrow;
                un[i + j] = static_cast<uint32_t>(diff);
                borrow = static_cast<int64_t>(product >> 32) - (diff >> 32);
            }
            const int64_t top = static_cast<int64_t>(un[j + n]) - borrow;
            un[j + n] = static_cast<uint32_t>(top);
            q[j] = static_cast<uint32_t>(qhat);

            if (top < 0) {
                --q[j];
                uint64_t carry = 0;
                for (size_t i = 0; i < n; ++i) {
                    const uint64_t sum = static_cast<uint64_t>(un[i + j]) + vn[i] + carry;
                    un[i + j] = static_cast<uint32_t>(sum);
                    carry = sum >> 32;
                }
                un[j + n] = static_cast<uint32_t>(static_cast<uint64_t>(un[j + n]) + carry);
            }
        }

        trim_limbs(q);
        quotient = move(q);

        limbs r(n, 0);
        for (size_t i = 0; i < n; ++i) {
            r[i] = un[i];
        }
        trim_limbs(r);
        remainder = shr_limbs(r, shift);
    }

    uint32_t inverse_mod_2_32(const uint32_t value) noexcept {
        uint32_t x = 1;
        for (int i = 0; i < 6; ++i) {
            x *= 2U - value * x;
        }
        return x;
    }

    limbs montgomery_mul(const limbs& lhs, const limbs& rhs, const limbs& modulus, const uint32_t n0) {
        const size_t n = modulus.size();
        limbs a(n, 0);
        limbs b(n, 0);
        for (size_t i = 0; i < n && i < lhs.size(); ++i) {
            a[i] = lhs[i];
        }
        for (size_t i = 0; i < n && i < rhs.size(); ++i) {
            b[i] = rhs[i];
        }
        limbs t(2 * n + 1, 0);

        for (size_t i = 0; i < n; ++i) {
            uint64_t carry = 0;
            for (size_t j = 0; j < n; ++j) {
                const uint64_t current = static_cast<uint64_t>(t[i + j]) + static_cast<uint64_t>(a[i]) * b[j] + carry;
                t[i + j] = static_cast<uint32_t>(current);
                carry = current >> 32;
            }
            size_t index = i + n;
            while (carry != 0 && index < t.size()) {
                const uint64_t current = static_cast<uint64_t>(t[index]) + carry;
                t[index] = static_cast<uint32_t>(current);
                carry = current >> 32;
                ++index;
            }
        }

        for (size_t i = 0; i < n; ++i) {
            const uint32_t u = t[i] * n0;
            uint64_t carry = 0;
            for (size_t j = 0; j < n; ++j) {
                const uint64_t current =
                        static_cast<uint64_t>(t[i + j]) + static_cast<uint64_t>(u) * modulus[j] + carry;
                t[i + j] = static_cast<uint32_t>(current);
                carry = current >> 32;
            }
            size_t index = i + n;
            while (carry != 0 && index < t.size()) {
                const uint64_t current = static_cast<uint64_t>(t[index]) + carry;
                t[index] = static_cast<uint32_t>(current);
                carry = current >> 32;
                ++index;
            }
        }

        limbs result(n + 1, 0);
        for (size_t i = 0; i <= n; ++i) {
            result[i] = t[n + i];
        }
        trim_limbs(result);
        if (compare_limbs(result, modulus) >= 0) {
            result = sub_limbs(result, modulus);
        }
        return result;
    }

    limbs to_montgomery(const limbs& value, const limbs& modulus) {
        const limbs shifted = shl_limbs(value, 32 * modulus.size());
        limbs quotient;
        limbs remainder;
        div_mod_limbs(shifted, modulus, quotient, remainder);
        return remainder;
    }

    void ensure_size_limit(const limbs& value) {
        if (value.size() > bigint_max_bytes / 4) {
            NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
        }
    }
} // namespace


bigint::bigint() noexcept = default;

bigint::bigint(const uint64_t value) {
    if (value != 0) {
        limbs_.push_back(static_cast<uint32_t>(value & 0xFFFFFFFFU));
        const auto high = static_cast<uint32_t>(value >> 32);
        if (high != 0) {
            limbs_.push_back(high);
        }
    }
}

bigint::bigint(vector<uint32_t> limbs) noexcept :
limbs_(move(limbs)) {
    trim_limbs(limbs_);
}

bigint::bigint(const bigint& other) = default;

bigint::bigint(bigint&& other) noexcept :
limbs_(move(other.limbs_)) {
    other.limbs_.clear();
}

bigint& bigint::operator=(const bigint& other) = default;

bigint& bigint::operator=(bigint&& other) noexcept {
    if (this != &other) {
        limbs_ = move(other.limbs_);
        other.limbs_.clear();
    }
    return *this;
}

bigint::~bigint() {
    if (!limbs_.empty()) {
        volatile uint32_t* data = limbs_.data();
        for (size_t i = 0; i < limbs_.size(); ++i) {
            data[i] = 0;
        }
    }
}

void bigint::trim() noexcept { trim_limbs(limbs_); }

bigint bigint::from_bytes(const const_byte_view data, const bool big_endian) {
    if (data.size() > bigint_max_bytes) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint input exceeds 16384 bits"));
    }
    limbs value;
    if (!data.empty()) {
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
    const size_t needed = limbs_.empty() ? 1 : (bit_length() + 7) / 8;
    size_t target = length;
    if (target == 0) {
        target = needed;
    }
    if (target < needed) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint byte length is too small"));
    }
    if (target > bigint_max_bytes) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint output exceeds 16384 bits"));
    }
    byte_vector result(target, 0);
    for (size_t i = 0; i < limbs_.size(); ++i) {
        const uint32_t limb = limbs_[i];
        for (size_t byte_index = 0; byte_index < 4; ++byte_index) {
            const size_t index = i * 4 + byte_index;
            if (index >= target) {
                break;
            }
            const auto current = static_cast<byte_t>((limb >> (8 * byte_index)) & 0xFFU);
            result[big_endian ? target - 1 - index : index] = current;
        }
    }
    return result;
}

bool bigint::is_zero() const noexcept { return limbs_.empty(); }

bool bigint::is_odd() const noexcept { return !limbs_.empty() && (limbs_[0] & 1U) != 0; }

size_t bigint::bit_length() const noexcept {
    if (limbs_.empty()) {
        return 0;
    }
    uint32_t top = limbs_.back();
    size_t bits = 0;
    while (top != 0) {
        ++bits;
        top >>= 1;
    }
    return 32 * (limbs_.size() - 1) + bits;
}

bool bigint::bit(const size_t index) const noexcept {
    const size_t limb_index = index / 32;
    if (limb_index >= limbs_.size()) {
        return false;
    }
    return ((limbs_[limb_index] >> (index % 32)) & 1U) != 0;
}

int bigint::compare(const bigint& other) const noexcept { return compare_limbs(limbs_, other.limbs_); }

bigint bigint::add(const bigint& other) const {
    limbs result = add_limbs(limbs_, other.limbs_);
    ensure_size_limit(result);
    return bigint(move(result));
}

bigint bigint::sub(const bigint& other) const {
    if (compare_limbs(limbs_, other.limbs_) < 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint subtraction underflow"));
    }
    return bigint(sub_limbs(limbs_, other.limbs_));
}

bigint bigint::mul(const bigint& other) const {
    limbs result = mul_limbs(limbs_, other.limbs_);
    ensure_size_limit(result);
    return bigint(move(result));
}

bigint bigint::shl(const size_t bits) const {
    if (bits == 0 || limbs_.empty()) {
        return *this;
    }
    if (bit_length() + bits > bigint_max_bytes * 8) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint exceeds 16384 bits"));
    }
    return bigint(shl_limbs(limbs_, bits));
}

bigint bigint::shr(const size_t bits) const {
    if (bits == 0) {
        return *this;
    }
    return bigint(shr_limbs(limbs_, bits));
}

void bigint::div_mod(const bigint& dividend, const bigint& divisor, bigint& quotient, bigint& remainder) {
    limbs q;
    limbs r;
    div_mod_limbs(dividend.limbs_, divisor.limbs_, q, r);
    quotient = bigint(move(q));
    remainder = bigint(move(r));
}

bigint bigint::mod(const bigint& modulus) const {
    if (modulus.limbs_.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    limbs q;
    limbs r;
    div_mod_limbs(limbs_, modulus.limbs_, q, r);
    return bigint(move(r));
}

bigint bigint::mod_add(const bigint& other, const bigint& modulus) const {
    if (modulus.limbs_.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const bigint lhs = mod(modulus);
    const bigint rhs = other.mod(modulus);
    limbs result = add_limbs(lhs.limbs_, rhs.limbs_);
    if (compare_limbs(result, modulus.limbs_) >= 0) {
        result = sub_limbs(result, modulus.limbs_);
    }
    return bigint(move(result));
}

bigint bigint::mod_sub(const bigint& other, const bigint& modulus) const {
    if (modulus.limbs_.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    const bigint lhs = mod(modulus);
    const bigint rhs = other.mod(modulus);
    limbs result = add_limbs(sub_limbs(modulus.limbs_, rhs.limbs_), lhs.limbs_);
    if (compare_limbs(result, modulus.limbs_) >= 0) {
        result = sub_limbs(result, modulus.limbs_);
    }
    return bigint(move(result));
}

bigint bigint::mod_mul(const bigint& other, const bigint& modulus) const {
    if (modulus.limbs_.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    if (modulus.limbs_.size() == 1 && modulus.limbs_[0] == 1) {
        return bigint();
    }
    const bigint lhs = mod(modulus);
    const bigint rhs = other.mod(modulus);
    if (modulus.is_odd()) {
        const uint32_t n0 = 0U - inverse_mod_2_32(modulus.limbs_[0]);
        const limbs lhs_m = to_montgomery(lhs.limbs_, modulus.limbs_);
        const limbs rhs_m = to_montgomery(rhs.limbs_, modulus.limbs_);
        const limbs product = montgomery_mul(lhs_m, rhs_m, modulus.limbs_, n0);
        limbs one(1, 1);
        return bigint(montgomery_mul(product, one, modulus.limbs_, n0));
    }
    limbs product = mul_limbs(lhs.limbs_, rhs.limbs_);
    limbs q;
    limbs r;
    div_mod_limbs(product, modulus.limbs_, q, r);
    return bigint(move(r));
}

bigint bigint::mod_exp(const bigint& exponent, const bigint& modulus) const {
    if (modulus.limbs_.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    if (modulus.limbs_.size() == 1 && modulus.limbs_[0] == 1) {
        return bigint();
    }
    const bigint base = mod(modulus);
    if (exponent.is_zero()) {
        return bigint(1).mod(modulus);
    }
    if (modulus.is_odd()) {
        const uint32_t n0 = 0U - inverse_mod_2_32(modulus.limbs_[0]);
        limbs one(1, 1);
        limbs r0 = to_montgomery(one, modulus.limbs_);
        limbs r1 = to_montgomery(base.limbs_, modulus.limbs_);
        for (size_t i = exponent.bit_length(); i-- > 0;) {
            limbs product = montgomery_mul(r0, r1, modulus.limbs_, n0);
            limbs square0 = montgomery_mul(r0, r0, modulus.limbs_, n0);
            limbs square1 = montgomery_mul(r1, r1, modulus.limbs_, n0);
            if (exponent.bit(i)) {
                r0 = move(product);
                r1 = move(square1);
            } else {
                r0 = move(square0);
                r1 = move(product);
            }
        }
        return bigint(montgomery_mul(r0, one, modulus.limbs_, n0));
    }
    bigint result = bigint(1).mod(modulus);
    for (size_t i = exponent.bit_length(); i-- > 0;) {
        result = result.mod_mul(result, modulus);
        if (exponent.bit(i)) {
            result = result.mod_mul(base, modulus);
        }
    }
    return result;
}

optional<bigint> bigint::mod_inverse(const bigint& modulus) const {
    if (modulus.limbs_.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("bigint modulus is zero"));
    }
    if (modulus.limbs_.size() == 1 && modulus.limbs_[0] == 1) {
        return none;
    }
    const bigint value = mod(modulus);
    if (value.is_zero()) {
        return none;
    }
    bigint r = modulus;
    bigint next_r = value;
    bigint t(0);
    bigint next_t(1);
    while (!next_r.is_zero()) {
        bigint quotient;
        bigint remainder;
        div_mod(r, next_r, quotient, remainder);
        const bigint adjustment = quotient.mod_mul(next_t, modulus);
        const bigint next_next_t = t.mod_sub(adjustment, modulus);
        r = next_r;
        next_r = remainder;
        t = next_t;
        next_t = next_next_t;
    }
    if (r.compare(bigint(1)) != 0) {
        return none;
    }
    return t.mod(modulus);
}

void bigint::conditional_assign(const bigint& other, const bool condition) {
    const size_t count = limbs_.size() > other.limbs_.size() ? limbs_.size() : other.limbs_.size();
    limbs_.resize(count, 0);
    const uint32_t mask = condition ? 0xFFFFFFFFU : 0U;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t candidate = i < other.limbs_.size() ? other.limbs_[i] : 0U;
        limbs_[i] = (limbs_[i] & ~mask) | (candidate & mask);
    }
    trim_limbs(limbs_);
}

NEFORCE_END_NAMESPACE__
