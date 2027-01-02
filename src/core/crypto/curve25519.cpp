#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include "crypto_internal.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    struct gf {
        int64_t v[16];
    };

    const gf GF_ZERO = {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
    const gf GF_ONE = {{1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
    const gf GF_121665 = {{0xDB41, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
    const gf GF_D2 = {{0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e,
                       0xfce7, 0x56df, 0xd9dc, 0x2406}};
    const gf GF_BASE_X = {{0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231,
                           0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169}};
    const gf GF_BASE_Y = {{0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
                           0x6666, 0x6666, 0x6666, 0x6666, 0x6666}};

    const byte_t FIELD_D_BYTES[32] = {0x52, 0x03, 0x6c, 0xee, 0x2b, 0x6f, 0xfe, 0x73, 0x8c, 0xc7, 0x40,
                                      0x79, 0x77, 0x79, 0xe8, 0x98, 0x00, 0x70, 0x0a, 0x4d, 0x41, 0x41,
                                      0xd8, 0xab, 0x75, 0xeb, 0x4d, 0xca, 0x13, 0x59, 0x78, 0xa3};
    const byte_t FIELD_SQRTM1_BYTES[32] = {0x2b, 0x83, 0x24, 0x80, 0x4f, 0xc1, 0xdf, 0x0b, 0x2b, 0x4d, 0x00,
                                           0x99, 0x3d, 0xfb, 0xd7, 0xa7, 0x2f, 0x43, 0x18, 0x06, 0xad, 0x2f,
                                           0xe4, 0x78, 0xc4, 0xee, 0x1b, 0x27, 0x4a, 0x0e, 0xa0, 0xb0};
    const byte_t ORDER_L_BYTES[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7,
                                      0xa2, 0xde, 0xf9, 0xde, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10};

    const bigint FIELD_MODULUS = bigint(1).shl(255).sub(bigint(19));
    const bigint GROUP_ORDER = bigint::from_bytes({ORDER_L_BYTES, 32}, false);
    const bigint FIELD_D = bigint::from_bytes({FIELD_D_BYTES, 32});
    const bigint FIELD_SQRT_M1 = bigint::from_bytes({FIELD_SQRTM1_BYTES, 32});

    const bigint& field_modulus() { return FIELD_MODULUS; }

    const bigint& group_order() { return GROUP_ORDER; }

    const bigint& field_d() { return FIELD_D; }

    const bigint& field_sqrt_m1() { return FIELD_SQRT_M1; }

    void set25519(gf& out, const gf& value) {
        for (int i = 0; i < 16; ++i) {
            out.v[i] = value.v[i];
        }
    }

    void car25519(gf& value) {
        for (int i = 0; i < 16; ++i) {
            value.v[i] += static_cast<int64_t>(1) << 16;
            const int64_t carry = value.v[i] >> 16;
            if (i < 15) {
                value.v[i + 1] += carry - 1;
            } else {
                value.v[0] += 38 * (carry - 1);
            }
            value.v[i] -= carry * (static_cast<int64_t>(1) << 16);
        }
    }

    void sel25519(gf& lhs, gf& rhs, const int condition) {
        const int64_t mask = ~static_cast<int64_t>(condition - 1);
        for (int i = 0; i < 16; ++i) {
            const int64_t temporary = mask & (lhs.v[i] ^ rhs.v[i]);
            lhs.v[i] ^= temporary;
            rhs.v[i] ^= temporary;
        }
    }

    void pack25519(byte_t* out, const gf& value) {
        gf t;
        gf m;
        set25519(t, value);
        car25519(t);
        car25519(t);
        car25519(t);
        for (int round = 0; round < 2; ++round) {
            m.v[0] = t.v[0] - 0xffed;
            for (ptrdiff_t i = 1; i < 15; ++i) {
                m.v[i] = t.v[i] - 0xffff - ((m.v[i - 1] >> 16) & 1);
                m.v[i - 1] &= 0xffff;
            }
            m.v[15] = t.v[15] - 0x7fff - ((m.v[14] >> 16) & 1);
            const int borrow = static_cast<int>((m.v[15] >> 16) & 1);
            m.v[14] &= 0xffff;
            sel25519(t, m, 1 - borrow);
        }
        for (ptrdiff_t i = 0; i < 16; ++i) {
            out[2L * i] = static_cast<byte_t>(t.v[i] & 0xff);
            out[2L * i + 1L] = static_cast<byte_t>(t.v[i] >> 8);
        }
    }

    void unpack25519(gf& out, const byte_t* in) {
        for (ptrdiff_t i = 0; i < 16; ++i) {
            out.v[i] = static_cast<int64_t>(in[2L * i]) + (static_cast<int64_t>(in[2L * i + 1L]) << 8);
        }
        out.v[15] &= 0x7fff;
    }

    void field_add(gf& out, const gf& lhs, const gf& rhs) {
        for (ptrdiff_t i = 0; i < 16; ++i) {
            out.v[i] = lhs.v[i] + rhs.v[i];
        }
    }

    void field_sub(gf& out, const gf& lhs, const gf& rhs) {
        for (ptrdiff_t i = 0; i < 16; ++i) {
            out.v[i] = lhs.v[i] - rhs.v[i];
        }
    }

    void field_mul(gf& out, const gf& lhs, const gf& rhs) {
        int64_t product[31] = {0};
        for (ptrdiff_t i = 0; i < 16; ++i) {
            for (ptrdiff_t j = 0; j < 16; ++j) {
                product[i + j] += lhs.v[i] * rhs.v[j];
            }
        }
        for (ptrdiff_t i = 0; i < 15; ++i) {
            product[i] += 38 * product[i + 16];
        }
        for (ptrdiff_t i = 0; i < 16; ++i) {
            out.v[i] = product[i];
        }
        car25519(out);
        car25519(out);
    }

    void field_square(gf& out, const gf& value) { field_mul(out, value, value); }

    void field_invert(gf& out, const gf& value) {
        gf c;
        set25519(c, value);
        for (int a = 253; a >= 0; --a) {
            field_square(c, c);
            if (a != 2 && a != 4) {
                field_mul(c, c, value);
            }
        }
        set25519(out, c);
    }

    void point_cswap(gf p[4], gf q[4], const int condition) {
        for (int i = 0; i < 4; ++i) {
            sel25519(p[i], q[i], condition);
        }
    }

    void point_add(gf p[4], gf q[4]) {
        gf a;
        gf b;
        gf c;
        gf d;
        gf t;
        gf e;
        gf f;
        gf g;
        gf h;
        field_sub(a, p[1], p[0]);
        field_sub(t, q[1], q[0]);
        field_mul(a, a, t);
        field_add(b, p[0], p[1]);
        field_add(t, q[0], q[1]);
        field_mul(b, b, t);
        field_mul(c, p[3], q[3]);
        field_mul(c, c, GF_D2);
        field_mul(d, p[2], q[2]);
        field_add(d, d, d);
        field_sub(e, b, a);
        field_sub(f, d, c);
        field_add(g, d, c);
        field_add(h, b, a);
        field_mul(p[0], e, f);
        field_mul(p[1], h, g);
        field_mul(p[2], g, f);
        field_mul(p[3], e, h);
    }

    void point_scalarmult(gf p[4], gf q[4], const byte_t* scalar) {
        set25519(p[0], GF_ZERO);
        set25519(p[1], GF_ONE);
        set25519(p[2], GF_ONE);
        set25519(p[3], GF_ZERO);
        for (int i = 255; i >= 0; --i) {
            const int bit = (scalar[i / 8] >> (i & 7)) & 1;
            point_cswap(p, q, bit);
            point_add(q, p);
            point_add(p, p);
            point_cswap(p, q, bit);
        }
    }

    void point_scalarbase(gf p[4], const byte_t* scalar) {
        gf q[4];
        set25519(q[0], GF_BASE_X);
        set25519(q[1], GF_BASE_Y);
        set25519(q[2], GF_ONE);
        field_mul(q[3], GF_BASE_X, GF_BASE_Y);
        point_scalarmult(p, q, scalar);
    }

    int point_parity(const gf& value) {
        byte_t packed[32];
        pack25519(packed, value);
        return packed[0] & 1;
    }

    void point_pack(byte_t* out, gf p[4]) {
        gf tx;
        gf ty;
        gf zi;
        field_invert(zi, p[2]);
        field_mul(tx, p[0], zi);
        field_mul(ty, p[1], zi);
        pack25519(out, ty);
        out[31] ^= static_cast<byte_t>(point_parity(tx) << 7);
    }

    bool point_is_identity(const gf p[4]) {
        byte_t x[32];
        byte_t y[32];
        byte_t z[32];
        pack25519(x, p[0]);
        pack25519(y, p[1]);
        pack25519(z, p[2]);
        byte_t nonzero = 0;
        for (int i = 0; i < 32; ++i) {
            nonzero |= x[i];
            nonzero |= static_cast<byte_t>(y[i] ^ z[i]);
        }
        return nonzero == 0;
    }

    bool point_is_in_prime_order_subgroup(const gf p[4]) {
        gf candidate[4];
        for (int i = 0; i < 4; ++i) {
            set25519(candidate[i], p[i]);
        }
        gf result[4];
        point_scalarmult(result, candidate, ORDER_L_BYTES);
        return point_is_identity(result);
    }

    bool point_is_valid_public_point(const gf p[4]) {
        return !point_is_identity(p) && point_is_in_prime_order_subgroup(p);
    }

    bool point_decompress(const byte_t* in, gf p[4]) {
        byte_t y_bytes[32];
        for (int i = 0; i < 32; ++i) {
            y_bytes[i] = in[i];
        }
        const bool sign = (y_bytes[31] & 0x80) != 0;
        y_bytes[31] &= 0x7f;

        const bigint& modulus = field_modulus();
        const bigint y = bigint::from_bytes({y_bytes, 32}, false);
        if (y.compare(modulus) >= 0) {
            return false;
        }
        const bigint y2 = y.mod_mul(y, modulus);
        const bigint u = y2.mod_sub(bigint(1), modulus);
        const bigint v = field_d().mod_mul(y2, modulus).mod_add(bigint(1), modulus);
        const bigint v3 = v.mod_mul(v, modulus).mod_mul(v, modulus);
        const bigint v7 = v3.mod_mul(v3, modulus).mod_mul(v, modulus);
        const bigint exponent = bigint(1).shl(252).sub(bigint(3));
        bigint x = u.mod_mul(v3, modulus).mod_mul(u.mod_mul(v7, modulus).mod_exp_public(exponent, modulus), modulus);
        const bigint vx2 = v.mod_mul(x.mod_mul(x, modulus), modulus);
        if (vx2.compare(u) != 0) {
            if (vx2.compare(modulus.mod_sub(u, modulus)) != 0) {
                return false;
            }
            x = x.mod_mul(field_sqrt_m1(), modulus);
        }
        if (x.is_zero() && sign) {
            return false;
        }
        if ((x.bit(0) ? 1 : 0) != (sign ? 1 : 0)) {
            x = modulus.mod_sub(x, modulus);
        }

        byte_vector x_bytes = x.to_fixed_bytes(32, false);
        unpack25519(p[0], x_bytes.data());
        unpack25519(p[1], y_bytes);
        set25519(p[2], GF_ONE);
        field_mul(p[3], p[0], p[1]);
        return true;
    }

    bool point_decompress_valid(const byte_t* in, gf p[4]) {
        return point_decompress(in, p) && point_is_valid_public_point(p);
    }

    void scalar_reduce(byte_t out[32], const byte_t in[64]) {
        const bigint scalar = bigint::from_bytes({in, 64}, false);
        const bigint reduced = scalar.mod(group_order());
        const byte_vector bytes = reduced.to_fixed_bytes(32, false);
        for (size_t i = 0; i < 32; ++i) {
            out[i] = bytes[i];
        }
    }

    void hash_sha512(byte_t out[64], const_byte_view data) {
        const byte_vector digest = SHA512::hash(data);
        for (size_t i = 0; i < 64; ++i) {
            out[i] = digest[i];
        }
    }

    bool verify_ed25519(const ed25519_public_key& public_key, const_byte_view message, const_byte_view signature,
                        const bool validate_public_key) {
        if (signature.size() != 64) {
            return false;
        }
        const bigint& order = group_order();
        const bigint s = bigint::from_bytes({signature.data() + 32, 32}, false);
        if (s.compare(order) >= 0) {
            return false;
        }

        gf public_point[4];
        if (!point_decompress(public_key.data(), public_point)) {
            return false;
        }
        if (validate_public_key && !point_is_valid_public_point(public_point)) {
            return false;
        }

        byte_vector challenge_input;
        challenge_input.reserve(64 + 32 + message.size());
        challenge_input.insert(challenge_input.end(), const_byte_view{signature.data(), 32});
        challenge_input.insert(challenge_input.end(), const_byte_view{public_key.data(), 32});
        challenge_input.insert(challenge_input.end(), message);
        byte_t challenge_hash[64];
        hash_sha512(challenge_hash, challenge_input.view());
        byte_t challenge[32];
        scalar_reduce(challenge, challenge_hash);

        for (int i = 0; i < 16; ++i) {
            public_point[0].v[i] = -public_point[0].v[i];
        }
        gf result[4];
        point_scalarbase(result, signature.data() + 32);
        gf negated[4];
        point_scalarmult(negated, public_point, challenge);
        point_add(result, negated);

        byte_t encoded[32];
        point_pack(encoded, result);
        return constant_time_equal(encoded, signature.data(), 32);
    }
} // namespace


x25519_private_key x25519::generate_private() {
    x25519_private_key key{};
    secret generator;
    for (size_t i = 0; i < 32; ++i) {
        key[i] = static_cast<byte_t>(generator());
    }
    return key;
}

x25519_public_key x25519::public_from_private(const x25519_private_key& private_key) {
    x25519_public_key base{};
    base[0] = 9;
    return exchange(private_key, base);
}

x25519_public_key x25519::exchange(const x25519_private_key& private_key, const x25519_public_key& peer_public) {
    byte_t scalar[32];
    const inner::scrub_guard scalar_guard(scalar, sizeof(scalar));
    for (size_t i = 0; i < 32; ++i) {
        scalar[i] = private_key[i];
    }
    scalar[0] &= 248;
    scalar[31] = static_cast<byte_t>((scalar[31] & 127) | 64);

    gf x1;
    unpack25519(x1, peer_public.data());
    gf x2;
    gf z2;
    gf x3;
    gf z3;
    set25519(x2, GF_ONE);
    set25519(z2, GF_ZERO);
    set25519(x3, x1);
    set25519(z3, GF_ONE);

    int swap = 0;
    for (int i = 254; i >= 0; --i) {
        const int bit = (scalar[i >> 3] >> (i & 7)) & 1;
        swap ^= bit;
        sel25519(x2, x3, swap);
        sel25519(z2, z3, swap);
        swap = bit;

        gf a;
        gf aa;
        gf b;
        gf bb;
        gf e;
        gf c;
        gf d;
        gf da;
        gf cb;
        gf t;
        field_add(a, x2, z2);
        field_square(aa, a);
        field_sub(b, x2, z2);
        field_square(bb, b);
        field_sub(e, aa, bb);
        field_add(c, x3, z3);
        field_sub(d, x3, z3);
        field_mul(da, d, a);
        field_mul(cb, c, b);
        field_add(t, da, cb);
        field_square(x3, t);
        field_sub(t, da, cb);
        field_square(t, t);
        field_mul(z3, x1, t);
        field_mul(x2, aa, bb);
        field_mul(t, GF_121665, e);
        field_add(t, aa, t);
        field_mul(z2, e, t);
    }
    sel25519(x2, x3, swap);
    sel25519(z2, z3, swap);

    field_invert(z2, z2);
    field_mul(x2, x2, z2);
    gf result;
    set25519(result, x2);

    x25519_public_key output{};
    pack25519(output.data(), result);
    constexpr byte_t zero[32] = {0};

    // RFC 7748 section 6.1 requires rejecting all-zero shared secrets.
    // Every low-order peer point yields zero for every clamped private scalar,
    // so for honest keys this rejection is determined by the public peer point rather than by private-key material.
    // The rejection is retained because removing it would make low-order peer keys produce an all-zero shared secret.
    if (constant_time_equal(output.data(), zero, 32)) {
        NEFORCE_THROW_EXCEPTION(value_exception("X25519 produced an all-zero shared secret"));
    }

    return output;
}

bool ed25519::is_valid_private_key(const ed25519_private_key& private_key) noexcept {
    byte_t accumulator = 0;
    for (size_t i = 0; i < private_key.size(); ++i) {
        accumulator = static_cast<byte_t>(accumulator | private_key[i]);
    }
    return accumulator != 0;
}

ed25519_private_key ed25519::generate_private() {
    ed25519_private_key seed{};
    secret generator;
    for (size_t i = 0; i < 32; ++i) {
        seed[i] = static_cast<byte_t>(generator());
    }
    return seed;
}

ed25519_public_key ed25519::public_from_private(const ed25519_private_key& private_key) {
    if (!is_valid_private_key(private_key)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ed25519 private key seed is not initialized"));
    }
    byte_t h[64];
    const inner::scrub_guard h_guard(h, sizeof(h));
    hash_sha512(h, {private_key.data(), 32});
    byte_t scalar[32];
    const inner::scrub_guard scalar_guard(scalar, sizeof(scalar));
    for (size_t i = 0; i < 32; ++i) {
        scalar[i] = h[i];
    }
    scalar[0] &= 248;
    scalar[31] = static_cast<byte_t>((scalar[31] & 127) | 64);
    gf public_point[4];
    point_scalarbase(public_point, scalar);
    ed25519_public_key output{};
    point_pack(output.data(), public_point);
    return output;
}

array<byte_t, 64> ed25519::sign(const ed25519_private_key& private_key, const_byte_view message) {
    if (!is_valid_private_key(private_key)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ed25519 private key seed is not initialized"));
    }
    byte_t h[64];
    const inner::scrub_guard h_guard(h, sizeof(h));
    hash_sha512(h, {private_key.data(), 32});
    byte_t scalar[32];
    const inner::scrub_guard scalar_guard(scalar, sizeof(scalar));
    for (size_t i = 0; i < 32; ++i) {
        scalar[i] = h[i];
    }
    scalar[0] &= 248;
    scalar[31] = static_cast<byte_t>((scalar[31] & 127) | 64);
    const byte_t* prefix = h + 32;

    gf public_point[4];
    point_scalarbase(public_point, scalar);
    ed25519_public_key public_key{};
    point_pack(public_key.data(), public_point);

    byte_vector nonce_input;
    nonce_input.reserve(32 + message.size());
    nonce_input.insert(nonce_input.end(), const_byte_view{prefix, 32});
    nonce_input.insert(nonce_input.end(), message);
    const inner::scrub_guard nonce_input_guard(nonce_input.data(), nonce_input.size());
    byte_t nonce_hash[64];
    const inner::scrub_guard nonce_hash_guard(nonce_hash, sizeof(nonce_hash));
    hash_sha512(nonce_hash, nonce_input.view());
    byte_t nonce[32];
    const inner::scrub_guard nonce_guard(nonce, sizeof(nonce));
    scalar_reduce(nonce, nonce_hash);

    gf r_point[4];
    point_scalarbase(r_point, nonce);
    byte_t r_bytes[32];
    point_pack(r_bytes, r_point);

    byte_vector challenge_input;
    challenge_input.reserve(64 + 32 + message.size());
    challenge_input.insert(challenge_input.end(), const_byte_view{r_bytes, 32});
    challenge_input.insert(challenge_input.end(), const_byte_view{public_key.data(), 32});
    challenge_input.insert(challenge_input.end(), message);
    byte_t challenge_hash[64];
    hash_sha512(challenge_hash, challenge_input.view());
    byte_t challenge[32];
    scalar_reduce(challenge, challenge_hash);

    const bigint& order = group_order();
    const bigint k = bigint::from_bytes({challenge, 32}, false);
    const bigint a = bigint::from_bytes({scalar, 32}, false);
    const bigint r = bigint::from_bytes({nonce, 32}, false);
    const bigint s = r.add(k.mod_mul(a, order)).mod(order);
    const byte_vector s_bytes = s.to_fixed_bytes(32, false);

    array<byte_t, 64> signature{};
    for (size_t i = 0; i < 32; ++i) {
        signature[i] = r_bytes[i];
        signature[32 + i] = s_bytes[i];
    }
    return signature;
}

bool ed25519::verify(const ed25519_public_key& public_key, const_byte_view message, const_byte_view signature) {
    return verify_ed25519(public_key, message, signature, true);
}

bool ed25519::verify_validated(const ed25519_public_key& public_key, const_byte_view message,
                               const_byte_view signature) {
    return verify_ed25519(public_key, message, signature, false);
}

bool ed25519::is_valid_public_key(const ed25519_public_key& public_key) {
    gf point[4];
    return point_decompress_valid(public_key.data(), point);
}

NEFORCE_END_NAMESPACE__
