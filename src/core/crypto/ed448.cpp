#include <NeForce/core/crypto/ed448.hpp>
#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/hash/shake256.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include "crypto_internal.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t ED448_POINT_SIZE = 57;
    constexpr size_t ED448_SIGNATURE_SIZE = 114;
    constexpr size_t ED448_HASH_SIZE = 114;
    constexpr size_t ED448_SCALAR_BITS = 448;

    constexpr byte_t ED448_BASE_X[56] = {0x5e, 0xc0, 0x0c, 0xc7, 0x2b, 0xa8, 0x26, 0x26, 0x8e, 0x93, 0x00, 0x8b,
                                         0xe1, 0x80, 0x3b, 0x43, 0x11, 0x65, 0xb6, 0x2a, 0xf7, 0x1a, 0xae, 0x12,
                                         0x64, 0xa4, 0xd3, 0xa3, 0x24, 0xe3, 0x6d, 0xea, 0x67, 0x17, 0x0f, 0x47,
                                         0x70, 0x65, 0x14, 0x9e, 0xda, 0x36, 0xbf, 0x22, 0xa6, 0x15, 0x1d, 0x22,
                                         0xed, 0x0d, 0xed, 0x6b, 0xc6, 0x70, 0x19, 0x4f};

    constexpr byte_t ED448_BASE_Y[56] = {0x14, 0xfa, 0x30, 0xf2, 0x5b, 0x79, 0x08, 0x98, 0xad, 0xc8, 0xd7, 0x4e,
                                         0x2c, 0x13, 0xbd, 0xfd, 0xc4, 0x39, 0x7c, 0xe6, 0x1c, 0xff, 0xd3, 0x3a,
                                         0xd7, 0xc2, 0xa0, 0x05, 0x1e, 0x9c, 0x78, 0x87, 0x40, 0x98, 0xa3, 0x6c,
                                         0x73, 0x73, 0xea, 0x4b, 0x62, 0xc7, 0xc9, 0x56, 0x37, 0x20, 0x76, 0x88,
                                         0x24, 0xbc, 0xb6, 0x6e, 0x71, 0x46, 0x3f, 0x69};

    constexpr byte_t ED448_ORDER_L[57] = {0xf3, 0x44, 0x58, 0xab, 0x92, 0xc2, 0x78, 0x23, 0x55, 0x8f, 0xc5, 0x8d,
                                          0x72, 0xc2, 0x6c, 0x21, 0x90, 0x36, 0xd6, 0xae, 0x49, 0xdb, 0x4e, 0xc4,
                                          0xe9, 0x23, 0xca, 0x7c, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                          0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                          0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x3f, 0x00};

    constexpr byte_t ED448_DOM4[10] = {'S', 'i', 'g', 'E', 'd', '4', '4', '8', 0x00, 0x00};

    struct ed448_point {
        bigint x_;
        bigint y_;
        bigint z_;
        bigint t_;
    };

    const bigint ED448_FIELD_MODULUS = bigint(1).shl(448).sub(bigint(1).shl(224)).sub(bigint(1));
    const bigint ED448_GROUP_ORDER = bigint::from_bytes({ED448_ORDER_L, 57}, false);
    const bigint ED448_CURVE_D = ED448_FIELD_MODULUS.sub(bigint(39081));
    const bigint ED448_INVERSION_EXPONENT = ED448_FIELD_MODULUS.sub(bigint(2));
    const bigint ED448_SQUARE_ROOT_EXPONENT = bigint(1).shl(446).sub(bigint(1).shl(222));

    const bigint& field_modulus() { return ED448_FIELD_MODULUS; }

    const bigint& group_order() { return ED448_GROUP_ORDER; }

    const bigint& curve_d() { return ED448_CURVE_D; }

    const bigint& inversion_exponent() { return ED448_INVERSION_EXPONENT; }

    const bigint& square_root_exponent() { return ED448_SQUARE_ROOT_EXPONENT; }

    bigint field_add(const bigint& lhs, const bigint& rhs) { return lhs.mod_add(rhs, field_modulus()); }

    bigint field_sub(const bigint& lhs, const bigint& rhs) { return lhs.mod_sub(rhs, field_modulus()); }

    bigint field_mul(const bigint& lhs, const bigint& rhs) { return lhs.mod_mul(rhs, field_modulus()); }

    bigint field_square(const bigint& value) { return value.mod_mul(value, field_modulus()); }

    bigint field_invert(const bigint& value) { return value.mod_exp_public(inversion_exponent(), field_modulus()); }

    ed448_point point_identity() { return {bigint(0), bigint(1), bigint(1), bigint(0)}; }

    ed448_point make_base_point() {
        const bigint x = bigint::from_bytes({ED448_BASE_X, 56}, false);
        const bigint y = bigint::from_bytes({ED448_BASE_Y, 56}, false);
        return {x, y, bigint(1), field_mul(x, y)};
    }

    const ed448_point ED448_BASE_POINT = make_base_point();

    const ed448_point& base_point() { return ED448_BASE_POINT; }

    ed448_point point_add(const ed448_point& lhs, const ed448_point& rhs) {
        const bigint product_x = field_mul(lhs.x_, rhs.y_);
        const bigint product_y = field_mul(lhs.y_, rhs.x_);
        const bigint product_yy = field_mul(lhs.y_, rhs.y_);
        const bigint product_xx = field_mul(lhs.x_, rhs.x_);
        const bigint sum_x = field_add(product_x, product_y);
        const bigint difference_y = field_sub(product_yy, product_xx);
        const bigint product_z = field_mul(lhs.z_, rhs.z_);
        const bigint product_t = field_mul(field_mul(curve_d(), lhs.t_), rhs.t_);
        const bigint denominator_add = field_add(product_z, product_t);
        const bigint denominator_sub = field_sub(product_z, product_t);
        return {field_mul(sum_x, denominator_sub), field_mul(difference_y, denominator_add),
                field_mul(denominator_add, denominator_sub), field_mul(sum_x, difference_y)};
    }

    ed448_point point_negate(const ed448_point& value) {
        return {field_sub(bigint(0), value.x_), value.y_, value.z_, field_sub(bigint(0), value.t_)};
    }

    void point_conditional_swap(ed448_point& lhs, ed448_point& rhs, const bool condition) {
        const ed448_point temporary = lhs;
        lhs.x_.conditional_assign(rhs.x_, condition);
        lhs.y_.conditional_assign(rhs.y_, condition);
        lhs.z_.conditional_assign(rhs.z_, condition);
        lhs.t_.conditional_assign(rhs.t_, condition);
        rhs.x_.conditional_assign(temporary.x_, condition);
        rhs.y_.conditional_assign(temporary.y_, condition);
        rhs.z_.conditional_assign(temporary.z_, condition);
        rhs.t_.conditional_assign(temporary.t_, condition);
    }

    ed448_point point_scalar_multiply(const ed448_point& base, const bigint& scalar) {
        ed448_point accumulator = point_identity();
        ed448_point candidate = base;
        for (size_t index = ED448_SCALAR_BITS; index-- > 0;) {
            const bool bit = scalar.bit(index);
            point_conditional_swap(accumulator, candidate, bit);
            candidate = point_add(candidate, accumulator);
            accumulator = point_add(accumulator, accumulator);
            point_conditional_swap(accumulator, candidate, bit);
        }
        return accumulator;
    }

    ed448_point point_multiply_sum(const ed448_point& first_base, const bigint& first_scalar,
                                   const ed448_point& second_base, const bigint& second_scalar) {
        ed448_point result = point_identity();
        for (size_t index = ED448_SCALAR_BITS; index-- > 0;) {
            result = point_add(result, result);
            if (first_scalar.bit(index)) {
                result = point_add(result, first_base);
            }
            if (second_scalar.bit(index)) {
                result = point_add(result, second_base);
            }
        }
        return result;
    }

    byte_vector point_encode(const ed448_point& value) {
        const bigint z_inverse = field_invert(value.z_);
        const bigint x = field_mul(value.x_, z_inverse);
        const bigint y = field_mul(value.y_, z_inverse);
        byte_vector encoded = y.to_fixed_bytes(ED448_POINT_SIZE - 1, false);
        encoded.push_back(static_cast<byte_t>(x.is_odd() ? 0x80 : 0x00));
        return encoded;
    }

    bool point_decode(const const_byte_view encoded, ed448_point& value) {
        if (encoded.size() != ED448_POINT_SIZE) {
            return false;
        }
        if ((encoded[ED448_POINT_SIZE - 1] & 0x7F) != 0) {
            return false;
        }
        const bool sign = (encoded[ED448_POINT_SIZE - 1] & 0x80) != 0;
        const bigint y = bigint::from_bytes({encoded.data(), ED448_POINT_SIZE - 1}, false);
        if (y.compare(field_modulus()) >= 0) {
            return false;
        }
        const bigint y_squared = field_square(y);
        const bigint numerator = field_sub(y_squared, bigint(1));
        const bigint denominator = field_sub(field_mul(curve_d(), y_squared), bigint(1));
        if (denominator.is_zero()) {
            return false;
        }
        const bigint ratio = field_mul(numerator, field_invert(denominator));
        bigint x = ratio.mod_exp_public(square_root_exponent(), field_modulus());
        if (!field_sub(field_square(x), ratio).is_zero()) {
            return false;
        }
        if (x.is_zero() && sign) {
            return false;
        }
        if (x.is_odd() != sign) {
            x = field_sub(bigint(0), x);
        }
        value.x_ = x;
        value.y_ = y;
        value.z_ = bigint(1);
        value.t_ = field_mul(x, y);
        return true;
    }

    bool point_is_identity(const ed448_point& value) { return value.x_.is_zero() && value.y_.compare(value.z_) == 0; }

    bool point_is_in_prime_order_subgroup(const ed448_point& value) {
        return point_is_identity(point_scalar_multiply(value, group_order()));
    }

    bool point_is_valid_public_point(const ed448_point& value) {
        return !point_is_identity(value) && point_is_in_prime_order_subgroup(value);
    }

    bigint hash_to_scalar(const byte_vector& input) {
        const byte_vector digest = SHAKE256::hash(input.view(), ED448_HASH_SIZE);
        return bigint::from_bytes(digest.view(), false).mod(group_order());
    }

    void prune_scalar(byte_t scalar[57]) {
        scalar[0] &= 0xFC;
        scalar[56] = 0x00;
        scalar[55] |= 0x80;
    }
} // namespace


ed448_private_key ed448::generate_private() {
    ed448_private_key seed{};
    secret generator;
    for (size_t i = 0; i < 57; ++i) {
        seed[i] = static_cast<byte_t>(generator());
    }
    return seed;
}

ed448_public_key ed448::public_from_private(const ed448_private_key& private_key) {
    byte_t accumulator = 0;
    for (size_t index = 0; index < private_key.size(); ++index) {
        accumulator = static_cast<byte_t>(accumulator | private_key[index]);
    }
    if (accumulator == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ed448 private key seed is not initialized"));
    }
    const byte_vector expanded = SHAKE256::hash({private_key.data(), 57}, ED448_HASH_SIZE);
    const inner::scrub_guard expanded_guard(const_cast<byte_t*>(expanded.data()), expanded.size());
    byte_t scalar[57];
    const inner::scrub_guard scalar_guard(scalar, sizeof(scalar));
    for (size_t i = 0; i < 57; ++i) {
        scalar[i] = expanded[i];
    }
    prune_scalar(scalar);
    const byte_vector encoded =
            point_encode(point_scalar_multiply(base_point(), bigint::from_bytes({scalar, 57}, false)));
    ed448_public_key public_key{};
    for (size_t i = 0; i < 57; ++i) {
        public_key[i] = encoded[i];
    }
    return public_key;
}

ed448_signature ed448::sign(const ed448_private_key& private_key, const_byte_view message) {
    byte_t accumulator = 0;
    for (size_t index = 0; index < private_key.size(); ++index) {
        accumulator = static_cast<byte_t>(accumulator | private_key[index]);
    }
    if (accumulator == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ed448 private key seed is not initialized"));
    }
    const byte_vector expanded = SHAKE256::hash({private_key.data(), 57}, ED448_HASH_SIZE);
    const inner::scrub_guard expanded_guard(const_cast<byte_t*>(expanded.data()), expanded.size());
    byte_t scalar[57];
    const inner::scrub_guard scalar_guard(scalar, sizeof(scalar));
    for (size_t i = 0; i < 57; ++i) {
        scalar[i] = expanded[i];
    }
    prune_scalar(scalar);
    const bigint secret_scalar = bigint::from_bytes({scalar, 57}, false);
    const byte_vector public_key_bytes = point_encode(point_scalar_multiply(base_point(), secret_scalar));

    byte_vector nonce_input;
    nonce_input.reserve(10 + 57 + message.size());
    nonce_input.insert(nonce_input.end(), const_byte_view{ED448_DOM4, 10});
    nonce_input.insert(nonce_input.end(), const_byte_view{expanded.data() + 57, 57});
    nonce_input.insert(nonce_input.end(), message);
    const inner::scrub_guard nonce_input_guard(nonce_input.data(), nonce_input.size());
    const bigint nonce = hash_to_scalar(nonce_input);
    const byte_vector nonce_bytes = point_encode(point_scalar_multiply(base_point(), nonce));

    byte_vector challenge_input;
    challenge_input.reserve(10 + 57 + 57 + message.size());
    challenge_input.insert(challenge_input.end(), const_byte_view{ED448_DOM4, 10});
    challenge_input.insert(challenge_input.end(), nonce_bytes.view());
    challenge_input.insert(challenge_input.end(), public_key_bytes.view());
    challenge_input.insert(challenge_input.end(), message);
    const bigint challenge = hash_to_scalar(challenge_input);
    const bigint signature_scalar = nonce.add(challenge.mod_mul(secret_scalar, group_order())).mod(group_order());
    const byte_vector signature_scalar_bytes = signature_scalar.to_fixed_bytes(57, false);

    ed448_signature signature{};
    for (size_t i = 0; i < 57; ++i) {
        signature[i] = nonce_bytes[i];
        signature[57 + i] = signature_scalar_bytes[i];
    }
    return signature;
}

bool ed448::verify(const ed448_public_key& public_key, const_byte_view message, const_byte_view signature) {
    if (signature.size() != ED448_SIGNATURE_SIZE) {
        return false;
    }
    const bigint signature_scalar = bigint::from_bytes({signature.data() + 57, 57}, false);
    if (signature_scalar.compare(group_order()) >= 0) {
        return false;
    }
    ed448_point public_point;
    if (!point_decode({public_key.data(), ED448_POINT_SIZE}, public_point)) {
        return false;
    }
    if (!point_is_valid_public_point(public_point)) {
        return false;
    }

    byte_vector challenge_input;
    challenge_input.reserve(10 + 57 + 57 + message.size());
    challenge_input.insert(challenge_input.end(), const_byte_view{ED448_DOM4, 10});
    challenge_input.insert(challenge_input.end(), const_byte_view{signature.data(), 57});
    challenge_input.insert(challenge_input.end(), const_byte_view{public_key.data(), 57});
    challenge_input.insert(challenge_input.end(), message);
    const bigint challenge = hash_to_scalar(challenge_input);

    const ed448_point result =
            point_multiply_sum(base_point(), signature_scalar, point_negate(public_point), challenge);
    const byte_vector encoded = point_encode(result);
    return constant_time_equal(encoded.data(), signature.data(), ED448_POINT_SIZE);
}

bool ed448::is_valid_public_key(const ed448_public_key& public_key) {
    ed448_point point;
    return point_decode({public_key.data(), ED448_POINT_SIZE}, point) && point_is_valid_public_point(point);
}

NEFORCE_END_NAMESPACE__
