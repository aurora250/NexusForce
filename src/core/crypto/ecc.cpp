#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include "ct_arith.hpp"
#include "crypto_internal.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bigint hex_to_bigint(const string_view hex) {
        const optional<byte_vector> bytes = from_hex(hex);
        if (!bytes) {
            return bigint();
        }
        return bigint::from_bytes(bytes->view());
    }

    struct curve_params {
        ec_curve curve;
        size_t field_bytes;
        bigint p;
        bigint b;
        bigint gx;
        bigint gy;
        bigint n;
    };

    curve_params make_p256() {
        curve_params cp{ec_curve::secp256r1, 32, {}, {}, {}, {}, {}};
        cp.p = hex_to_bigint("FFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF");
        cp.b = hex_to_bigint("5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B");
        cp.gx = hex_to_bigint("6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296");
        cp.gy = hex_to_bigint("4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5");
        cp.n = hex_to_bigint("FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551");
        return cp;
    }

    curve_params make_p384() {
        curve_params cp{ec_curve::secp384r1, 48, {}, {}, {}, {}, {}};
        cp.p = hex_to_bigint(
                "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFFFF0000000000000000FFFFFFFF");
        cp.b = hex_to_bigint(
                "B3312FA7E23EE7E4988E056BE3F82D19181D9C6EFE8141120314088F5013875AC656398D8A2ED19D2A85C8EDD3EC2AEF");
        cp.gx = hex_to_bigint(
                "AA87CA22BE8B05378EB1C71EF320AD746E1D3B628BA79B9859F741E082542A385502F25DBF55296C3A545E3872760AB7");
        cp.gy = hex_to_bigint(
                "3617DE4A96262C6F5D9E98BF9292DC29F8F41DBD289A147CE9DA3113B5F0B8C00A60B1CE1D7E819D7A431D7C90EA0E5F");
        cp.n = hex_to_bigint(
                "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFC7634D81F4372DDF581A0DB248B0A77AECEC196ACCC52973");
        return cp;
    }

    curve_params make_p521() {
        curve_params cp{ec_curve::secp521r1, 66, {}, {}, {}, {}, {}};
        cp.p = bigint(1).shl(521).sub(bigint(1));
        cp.b = hex_to_bigint("0051953EB9618E1C9A1F929A21A0B68540EEA2DA725B99B315F3B8B489918EF109E156193951EC7E937B1652C"
                             "0BD3BB1BF073573DF883D2C34F1EF451FD46B503F00");
        cp.gx = hex_to_bigint("00C6858E06B70404E9CD9E3ECB662395B4429C648139053FB521F828AF606B4D3DBAA14B5E77EFE75928FE1D"
                              "C127A2FFA8DE3348B3C1856A429BF97E7E31C2E5BD66");
        cp.gy = hex_to_bigint("011839296A789A3BC0045C8A5FB42C7D1BD998F54449579B446817AFBD17273E662C97EE72995EF42640C550"
                              "B9013FAD0761353C7086A272C24088BE94769FD16650");
        cp.n = hex_to_bigint("01FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFA51868783BF2F966B7FCC0"
                             "148F709A5D03BB5C9B8899C47AEBB6FB71E91386409");
        return cp;
    }

    const curve_params p256 = make_p256();
    const curve_params p384 = make_p384();
    const curve_params p521 = make_p521();

    const curve_params& params_for(const ec_curve curve) noexcept {
        switch (curve) {
            case ec_curve::secp384r1:
                return p384;
            case ec_curve::secp521r1:
                return p521;
            default:
                return p256;
        }
    }

    constexpr size_t ct_limbs = inner::ct_max_limbs;

    inner::ct_curve_context make_ct_curve(const curve_params& cp) {
        inner::ct_curve_context context{};
        const size_t field_count = (cp.p.bit_length() + 31) / 32;
        const size_t order_count = (cp.n.bit_length() + 31) / 32;
        context.field_bytes = cp.field_bytes;
        context.order_bytes = (cp.n.bit_length() + 7) / 8;
        const byte_vector field_bytes = cp.p.to_fixed_bytes(cp.field_bytes);
        const byte_vector order_bytes = cp.n.to_fixed_bytes(context.order_bytes);
        uint32_t field_modulus[ct_limbs] = {};
        uint32_t order_modulus[ct_limbs] = {};
        inner::ct_from_bytes(field_modulus, field_count, field_bytes.data(), field_bytes.size());
        inner::ct_from_bytes(order_modulus, order_count, order_bytes.data(), order_bytes.size());
        inner::ct_mont_init(context.field, field_modulus, field_count, cp.p.bit_length());
        inner::ct_mont_init(context.order, order_modulus, order_count, cp.n.bit_length());

        uint32_t fixed[ct_limbs] = {};
        const byte_vector curve_b = cp.b.to_fixed_bytes(cp.field_bytes);
        inner::ct_from_bytes(fixed, field_count, curve_b.data(), curve_b.size());
        inner::ct_mont_mul(context.curve_b, fixed, context.field.r2, context.field);
        const byte_vector generator_x = cp.gx.to_fixed_bytes(cp.field_bytes);
        const byte_vector generator_y = cp.gy.to_fixed_bytes(cp.field_bytes);
        uint32_t x[ct_limbs] = {};
        uint32_t y[ct_limbs] = {};
        inner::ct_from_bytes(x, field_count, generator_x.data(), generator_x.size());
        inner::ct_from_bytes(y, field_count, generator_y.data(), generator_y.size());
        inner::ct_point_from_affine(context.generator, x, y, context.field);
        return context;
    }

    inner::ct_curve_context ct_params_for(const ec_curve curve) {
        const inner::ct_curve_context p256 = make_ct_curve(params_for(ec_curve::secp256r1));
        const inner::ct_curve_context p384 = make_ct_curve(params_for(ec_curve::secp384r1));
        const inner::ct_curve_context p521 = make_ct_curve(params_for(ec_curve::secp521r1));

        switch (curve) {
            case ec_curve::secp384r1:
                return p384;
            case ec_curve::secp521r1:
                return p521;
            default:
                return p256;
        }
    }

    void field_to_fixed(const bigint& value, const inner::ct_curve_context& context, uint32_t* fixed) {
        const byte_vector bytes = value.to_fixed_bytes(context.field_bytes);
        inner::ct_from_bytes(fixed, context.field.count, bytes.data(), bytes.size());
    }

    void scalar_to_fixed(const bigint& value, const inner::ct_curve_context& context, uint32_t* fixed) {
        const byte_vector bytes = value.to_fixed_bytes(context.order_bytes);
        inner::ct_from_bytes(fixed, context.order.count, bytes.data(), bytes.size());
    }

    void scalar_to_bigint(bigint& value, const uint32_t* fixed, const inner::ct_curve_context& context) {
        byte_vector bytes(context.order_bytes, 0);
        inner::ct_to_bytes(bytes.data(), bytes.size(), fixed, context.order.count);
        value = bigint::from_bytes(bytes.view());
    }

    void field_to_bigint(bigint& value, const uint32_t* fixed, const inner::ct_curve_context& context) {
        byte_vector bytes(context.field_bytes, 0);
        inner::ct_to_bytes(bytes.data(), bytes.size(), fixed, context.field.count);
        value = bigint::from_bytes(bytes.view());
    }

    void point_from_public(const bigint& x, const bigint& y, const inner::ct_curve_context& context,
                           inner::ct_point& point) {
        uint32_t fixed_x[ct_limbs] = {};
        uint32_t fixed_y[ct_limbs] = {};
        field_to_fixed(x, context, fixed_x);
        field_to_fixed(y, context, fixed_y);
        inner::ct_point_from_affine(point, fixed_x, fixed_y, context.field);
    }

    void digest_to_scalar(uint32_t* scalar, const const_byte_view digest, const inner::ct_curve_context& context) {
        bigint value = bigint::from_bytes(digest);
        const size_t total = digest.size() * 8;
        if (total > context.order.bits) {
            value = value.shr(total - context.order.bits);
        }
        const byte_vector bytes = value.to_fixed_bytes(context.order_bytes);
        inner::ct_from_bytes(scalar, context.order.count, bytes.data(), bytes.size());
        inner::ct_reduce_once(scalar, scalar, context.order);
        inner::ct_reduce_once(scalar, scalar, context.order);
    }

    void reduce_field_to_scalar(uint32_t* scalar, const uint32_t* field_element,
                                const inner::ct_curve_context& context) {
        inner::ct_copy(scalar, field_element, context.order.count);
        inner::ct_reduce_once(scalar, scalar, context.order);
        inner::ct_reduce_once(scalar, scalar, context.order);
    }

    void scalar_multiply(inner::ct_point& result, const uint32_t* scalar, const inner::ct_point& base,
                         const inner::ct_curve_context& context) {
        inner::ct_point_scalar_mul(result, scalar, base, context.order.bits, context.field);
    }

    void scalar_product(uint32_t* result, const uint32_t* lhs, const uint32_t* rhs,
                        const inner::ct_mont_context& order) {
        uint32_t converted[ct_limbs] = {};
        inner::ct_mont_mul(converted, lhs, order.r2, order);
        inner::ct_mont_mul(result, converted, rhs, order);
    }

    void affine_from_jacobian(const inner::ct_point& point, const inner::ct_curve_context& context, uint32_t* x,
                              uint32_t* y) {
        inner::ct_point_to_affine(x, y, point, context.field);
    }

    bool is_on_curve(const bigint& x, const bigint& y, const curve_params& cp) {
        if (x.compare(cp.p) >= 0 || y.compare(cp.p) >= 0) {
            return false;
        }
        const bigint y2 = y.mod_mul(y, cp.p);
        const bigint x3 = x.mod_mul(x, cp.p).mod_mul(x, cp.p);
        const bigint three_x = x.mod_add(x.mod_add(x, cp.p), cp.p);
        const bigint rhs = x3.mod_sub(three_x, cp.p).mod_add(cp.b, cp.p);
        return y2.compare(rhs) == 0;
    }

    byte_vector hmac_bytes(const digest_algorithm algorithm, const_byte_view key, const_byte_view data) {
        switch (algorithm) {
            case digest_algorithm::sha1:
                return HMAC::hash(hmac_algorithm::sha1, key, data);
            case digest_algorithm::sha256:
                return HMAC::hash(hmac_algorithm::sha256, key, data);
            case digest_algorithm::sha384:
                return HMAC::hash(hmac_algorithm::sha384, key, data);
            case digest_algorithm::sha512:
                return HMAC::hash(hmac_algorithm::sha512, key, data);
            default:
                return {};
        }
    }

    bigint bits_to_int(const_byte_view data, const size_t bits) {
        bigint value = bigint::from_bytes(data);
        const size_t total = data.size() * 8;
        if (total > bits) {
            value = value.shr(total - bits);
        }
        return value;
    }

    digest_algorithm default_digest(const ec_curve curve) {
        switch (curve) {
            case ec_curve::secp384r1:
                return digest_algorithm::sha384;
            case ec_curve::secp521r1:
                return digest_algorithm::sha512;
            default:
                return digest_algorithm::sha256;
        }
    }

    void rfc6979_candidate_to_fixed(uint32_t* fixed, const byte_t* candidate, const size_t bytes,
                                    const inner::ct_curve_context& context) {
        inner::ct_zero(fixed, context.order.count);
        const size_t total = bytes * 8;
        const size_t shift = total > context.order.bits ? total - context.order.bits : 0;
        for (size_t bit = 0; bit < context.order.bits; ++bit) {
            const size_t source = shift + bit;
            const byte_t current = candidate[bytes - 1 - source / 8];
            const uint32_t value = (static_cast<uint32_t>(current) >> (source % 8)) & 1U;
            fixed[bit / 32] |= value << (bit % 32);
        }
    }

    class rfc6979_generator {
    public:
        rfc6979_generator(const curve_params& cp, const inner::ct_curve_context& context, const uint32_t* private_key,
                          const_byte_view digest) :
        cp_(cp),
        context_(context),
        algorithm_(default_digest(cp.curve)),
        rlen_((cp.n.bit_length() + 7) / 8),
        v_(digest_size(algorithm_), 0x01),
        k_(digest_size(algorithm_), 0x00) {
            const bigint z = bits_to_int(digest, cp.n.bit_length()).mod(cp.n);
            byte_vector x(rlen_, 0);
            const inner::scrub_guard x_guard(x.data(), x.size());
            inner::ct_to_bytes(x.data(), x.size(), private_key, context.order.count);
            const byte_vector z_bytes = z.to_fixed_bytes(rlen_, true);
            byte_vector seed = v_;
            seed.push_back(0x00);
            seed.insert(seed.end(), const_byte_view(x.data(), x.size()));
            seed.insert(seed.end(), const_byte_view(z_bytes.data(), z_bytes.size()));
            k_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()),
                            const_byte_view(seed.data(), seed.size()));
            v_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()), const_byte_view(v_.data(), v_.size()));
            memory_zero(seed.data(), seed.size());
            seed = v_;
            seed.push_back(0x01);
            seed.insert(seed.end(), const_byte_view(x.data(), x.size()));
            seed.insert(seed.end(), const_byte_view(z_bytes.data(), z_bytes.size()));
            k_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()),
                            const_byte_view(seed.data(), seed.size()));
            v_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()), const_byte_view(v_.data(), v_.size()));
            memory_zero(seed.data(), seed.size());
        }

        ~rfc6979_generator() {
            memory_zero(v_.data(), v_.size());
            memory_zero(k_.data(), k_.size());
        }

        bigint next() {
            while (true) {
                byte_vector candidate;
                while (candidate.size() < rlen_) {
                    v_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()),
                                    const_byte_view(v_.data(), v_.size()));
                    candidate.insert(candidate.end(), const_byte_view(v_.data(), v_.size()));
                }
                // RFC 6979 candidate rejection is evaluated on fixed-width limbs so that the only
                // secret-dependent control flow is the intentional rejection branch below.
                // The rejection itself cannot be removed without changing RFC 6979 retry semantics.
                uint32_t fixed[ct_limbs] = {};
                const inner::scrub_guard fixed_guard(fixed, sizeof(fixed));
                rfc6979_candidate_to_fixed(fixed, candidate.data(), rlen_, context_);
                memory_zero(candidate.data(), candidate.size());

                uint32_t difference[ct_limbs] = {};
                const inner::scrub_guard difference_guard(difference, sizeof(difference));
                const uint32_t borrow = inner::ct_sub(difference, fixed, context_.order.modulus, context_.order.count);
                const uint32_t accepted = inner::ct_nonzero(fixed, context_.order.count) & borrow;
                if (accepted != 0) {
                    bigint value;
                    scalar_to_bigint(value, fixed, context_);
                    return value;
                }
                reject();
            }
        }

        void reject() {
            byte_vector seed = v_;
            seed.push_back(0x00);
            k_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()),
                            const_byte_view(seed.data(), seed.size()));
            v_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()), const_byte_view(v_.data(), v_.size()));
            memory_zero(seed.data(), seed.size());
        }

    private:
        const curve_params& cp_;
        const inner::ct_curve_context& context_;
        digest_algorithm algorithm_;
        size_t rlen_;
        byte_vector v_;
        byte_vector k_;
    };

    optional<ec_curve> parse_curve_oid(const asn1_element& element) {
        if (element.tag != asn1_tag::oid) {
            return none;
        }
        const optional<oid> value = oid::parse(element.value);
        if (!value) {
            return none;
        }
        return inner::curve_from_oid(value->encoded());
    }

    optional<ec_curve> curve_from_sec1_parameters(const asn1_element& parameters) {
        if (parameters.tag_class != asn1_class::context || parameters.tag_number != 0 || !parameters.constructed) {
            return none;
        }
        der_reader reader(parameters.raw);
        asn1_element wrapper;
        if (!reader.next(wrapper) || wrapper.tag_class != asn1_class::context || wrapper.tag_number != 0 ||
            !reader.enter(wrapper)) {
            return none;
        }
        asn1_element curve_oid;
        if (!reader.next(curve_oid) || curve_oid.tag != asn1_tag::oid || !reader.empty() || !reader.leave() ||
            !reader.empty()) {
            return none;
        }
        return parse_curve_oid(curve_oid);
    }

    bool valid_sec1_public_key(const asn1_element& parameters) {
        if (parameters.tag_class != asn1_class::context || parameters.tag_number != 1) {
            return false;
        }
        // Accept implicit tagging where [1] replaces the BIT STRING tag.
        if (!parameters.constructed) {
            return !parameters.value.empty() && parameters.value[0] <= 7;
        }
        der_reader reader(parameters.raw);
        asn1_element wrapper;
        if (!reader.next(wrapper) || wrapper.tag_class != asn1_class::context || wrapper.tag_number != 1 ||
            !reader.enter(wrapper)) {
            return false;
        }
        asn1_element bit_string;
        if (reader.next(bit_string)) {
            return bit_string.tag == asn1_tag::bit_string && !bit_string.value.empty() && bit_string.value[0] <= 7 &&
                   reader.empty() && reader.leave() && reader.empty();
        }
        // Some encoders place the raw BIT STRING content inside the constructed [1].
        return !wrapper.value.empty() && wrapper.value[0] <= 7;
    }

    struct private_material {
        ec_curve curve;
        bigint scalar;
    };

    optional<private_material> parse_sec1(const_byte_view der, optional<ec_curve> known_curve) {
        der_reader reader(der);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return none;
        }
        asn1_element version;
        if (!reader.next(version) || version.tag != asn1_tag::integer || version.value.size() != 1 ||
            version.value[0] != 1) {
            return none;
        }
        asn1_element key;
        if (!reader.next(key) || key.tag != asn1_tag::octet_string) {
            return none;
        }
        optional<ec_curve> curve = known_curve;
        bool parameters_seen = false;
        bool public_seen = false;
        asn1_element optional_part;
        while (reader.next(optional_part)) {
            if (optional_part.tag_class != asn1_class::context) {
                return none;
            }
            if (optional_part.tag_number == 0) {
                if (parameters_seen || public_seen || !optional_part.constructed) {
                    return none;
                }
                parameters_seen = true;
                const optional<ec_curve> parsed = curve_from_sec1_parameters(optional_part);
                if (!parsed || (curve.has_value() && *curve != *parsed)) {
                    return none;
                }
                curve = parsed;
            } else if (optional_part.tag_number == 1) {
                if (public_seen || !valid_sec1_public_key(optional_part)) {
                    return none;
                }
                public_seen = true;
            } else {
                return none;
            }
        }
        if (!curve || !reader.leave() || !reader.empty()) {
            return none;
        }
        const curve_params& cp = params_for(*curve);
        const bigint scalar = bigint::from_bytes(key.value);
        if (scalar.is_zero() || scalar.compare(cp.n) >= 0) {
            return none;
        }
        return private_material{*curve, scalar};
    }

    optional<private_material> parse_pkcs8(const_byte_view der) {
        der_reader reader(der);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return none;
        }
        asn1_element version;
        if (!reader.next(version) || version.tag != asn1_tag::integer) {
            return none;
        }
        asn1_element algorithm;
        if (!reader.next(algorithm) || algorithm.tag != asn1_tag::sequence || !reader.enter(algorithm)) {
            return none;
        }
        asn1_element algorithm_oid;
        if (!reader.next(algorithm_oid) || algorithm_oid.tag != asn1_tag::oid) {
            return none;
        }
        if (!inner::view_equals(algorithm_oid.value, inner::OID_EC_PUBLIC_KEY, sizeof(inner::OID_EC_PUBLIC_KEY))) {
            return none;
        }
        asn1_element curve_element;
        if (!reader.next(curve_element)) {
            return none;
        }
        const optional<ec_curve> curve = parse_curve_oid(curve_element);
        if (!curve || !reader.empty() || !reader.leave()) {
            return none;
        }
        asn1_element key;
        if (!reader.next(key) || key.tag != asn1_tag::octet_string || !reader.empty() || !reader.leave() ||
            !reader.empty()) {
            return none;
        }
        return parse_sec1(key.value, *curve);
    }

    enum class sequence_kind {
        sec1,
        pkcs8
    };

    sequence_kind detect_kind(const_byte_view der) {
        der_reader reader(der);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return sequence_kind::sec1;
        }
        asn1_element first;
        asn1_element second;
        if (!reader.next(first) || !reader.next(second)) {
            return sequence_kind::sec1;
        }
        return second.tag == asn1_tag::sequence ? sequence_kind::pkcs8 : sequence_kind::sec1;
    }
} // namespace


ec_public_key::ec_public_key() noexcept = default;

optional<ec_public_key> ec_public_key::parse(const ec_curve curve, const_byte_view point) {
    const curve_params& cp = params_for(curve);
    if (point.size() == 1 + 2 * cp.field_bytes && point[0] == 0x04) {
        const bigint x = bigint::from_bytes(const_byte_view(point.data() + 1, cp.field_bytes));
        const bigint y = bigint::from_bytes(const_byte_view(point.data() + 1 + cp.field_bytes, cp.field_bytes));
        if (!is_on_curve(x, y, cp)) {
            return none;
        }
        ec_public_key result;
        result.curve_ = curve;
        result.x_ = x;
        result.y_ = y;
        result.valid_ = true;
        return result;
    }
    if (point.size() == 1 + cp.field_bytes && (point[0] == 0x02 || point[0] == 0x03)) {
        const bigint x = bigint::from_bytes(const_byte_view(point.data() + 1, cp.field_bytes));
        if (x.compare(cp.p) >= 0) {
            return none;
        }
        const bigint x3 = x.mod_mul(x, cp.p).mod_mul(x, cp.p);
        const bigint three_x = x.mod_add(x.mod_add(x, cp.p), cp.p);
        const bigint rhs = x3.mod_sub(three_x, cp.p).mod_add(cp.b, cp.p);
        const bigint exponent = cp.p.add(bigint(1)).shr(2);
        bigint y = rhs.mod_exp_public(exponent, cp.p);
        if (y.mod_mul(y, cp.p).compare(rhs) != 0) {
            return none;
        }
        const bool want_odd = point[0] == 0x03;
        if ((y.bit(0) ? 1 : 0) != (want_odd ? 1 : 0)) {
            y = cp.p.mod_sub(y, cp.p);
        }
        ec_public_key result;
        result.curve_ = curve;
        result.x_ = x;
        result.y_ = y;
        result.valid_ = true;
        return result;
    }
    return none;
}

bool ec_public_key::is_valid() const noexcept { return valid_; }

ec_curve ec_public_key::curve() const noexcept { return curve_; }

byte_vector ec_public_key::encode() const {
    if (!valid_) {
        return {};
    }
    const curve_params& cp = params_for(curve_);
    byte_vector result;
    result.reserve(1 + 2 * cp.field_bytes);
    result.push_back(0x04);
    const byte_vector x = x_.to_fixed_bytes(cp.field_bytes);
    const byte_vector y = y_.to_fixed_bytes(cp.field_bytes);
    result.insert(result.end(), x.view());
    result.insert(result.end(), y.view());
    return result;
}

bool ec_public_key::verify(const_byte_view digest, const ecdsa_signature& signature) const {
    if (!valid_) {
        return false;
    }
    const curve_params& cp = params_for(curve_);
    if (signature.r.is_zero() || signature.s.is_zero() || signature.r.compare(cp.n) >= 0 ||
        signature.s.compare(cp.n) >= 0) {
        return false;
    }
    const inner::ct_curve_context& context = ct_params_for(curve_);
    uint32_t e[ct_limbs] = {};
    uint32_t r[ct_limbs] = {};
    uint32_t s[ct_limbs] = {};
    digest_to_scalar(e, digest, context);
    scalar_to_fixed(signature.r, context, r);
    scalar_to_fixed(signature.s, context, s);
    uint32_t w[ct_limbs] = {};
    inner::ct_mod_inverse_prime(w, s, context.order);
    uint32_t u1[ct_limbs] = {};
    uint32_t u2[ct_limbs] = {};
    scalar_product(u1, e, w, context.order);
    scalar_product(u2, r, w, context.order);
    inner::ct_point public_point;
    point_from_public(x_, y_, context, public_point);
    inner::ct_point p1;
    inner::ct_point p2;
    inner::ct_point sum;
    scalar_multiply(p1, u1, context.generator, context);
    scalar_multiply(p2, u2, public_point, context);
    inner::ct_point_add_complete(sum, p1, p2, context.field);
    uint32_t x[ct_limbs] = {};
    uint32_t y[ct_limbs] = {};
    affine_from_jacobian(sum, context, x, y);
    uint32_t reduced[ct_limbs] = {};
    reduce_field_to_scalar(reduced, x, context);
    return inner::ct_compare(reduced, r, context.order.count) == 0;
}

ec_private_key::ec_private_key() noexcept = default;

ec_private_key::~ec_private_key() {
    scalar_.clear();
    valid_ = false;
}

ec_private_key::ec_private_key(const ec_private_key& other) = default;

ec_private_key& ec_private_key::operator=(const ec_private_key& other) = default;

ec_private_key::ec_private_key(ec_private_key&& other) noexcept = default;

ec_private_key& ec_private_key::operator=(ec_private_key&& other) noexcept = default;

optional<ec_private_key> ec_private_key::parse(const_byte_view der) {
    if (der.empty()) {
        return none;
    }
    const optional<private_material> material =
            detect_kind(der) == sequence_kind::pkcs8 ? parse_pkcs8(der) : parse_sec1(der, none);
    if (!material) {
        return none;
    }
    ec_private_key result;
    result.curve_ = material->curve;
    result.scalar_ = material->scalar;
    result.valid_ = true;
    return result;
}

optional<ec_private_key> ec_private_key::parse(const_byte_view der, const ec_curve curve) {
    if (der.empty()) {
        return none;
    }
    const optional<private_material> material = parse_sec1(der, curve);
    if (!material) {
        return none;
    }
    ec_private_key result;
    result.curve_ = material->curve;
    result.scalar_ = material->scalar;
    result.valid_ = true;
    return result;
}

ec_private_key ec_private_key::generate(const ec_curve curve) {
    const curve_params& cp = params_for(curve);
    const inner::ct_curve_context& context = ct_params_for(curve);
    const size_t bits = cp.n.bit_length();
    const size_t length = (bits + 7) / 8;

    // Sample exactly n.bit_length() random bits.
    // The previous fixed 0x7F mask allowed 528-bit P-521 candidates and discarded about 98.4% of them;
    // the remaining >= n rejection probability is about 2^-32, 2^-194 and 2^-262 for P-256, P-384 and P-521 respectively.
    const auto top_mask = static_cast<byte_t>(bits % 8 == 0 ? 0xFFU : ((1U << (bits % 8)) - 1U));

    secret generator;
    while (true) {
        byte_vector bytes(length, 0);
        for (size_t i = 0; i < length; ++i) {
            bytes[i] = static_cast<byte_t>(generator());
        }
        bytes[0] &= top_mask;
        uint32_t fixed[ct_limbs] = {};
        const inner::scrub_guard fixed_guard(fixed, sizeof(fixed));
        inner::ct_from_bytes(fixed, context.order.count, bytes.data(), bytes.size());
        memory_zero(bytes.data(), bytes.size());

        uint32_t difference[ct_limbs] = {};
        const inner::scrub_guard difference_guard(difference, sizeof(difference));
        const uint32_t borrow = inner::ct_sub(difference, fixed, context.order.modulus, context.order.count);
        const uint32_t accepted = inner::ct_nonzero(fixed, context.order.count) & borrow;
        if (accepted != 0) {
            ec_private_key result;
            result.curve_ = curve;
            scalar_to_bigint(result.scalar_, fixed, context);
            result.valid_ = true;
            return result;
        }
    }
}

bool ec_private_key::is_valid() const noexcept {
    if (!valid_ || scalar_.is_zero()) {
        return false;
    }
    return scalar_.compare(params_for(curve_).n) < 0;
}

ec_curve ec_private_key::curve() const noexcept { return curve_; }

ec_public_key ec_private_key::public_key() const {
    if (!is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("EC private key is invalid"));
    }
    const inner::ct_curve_context& context = ct_params_for(curve_);
    uint32_t d[ct_limbs] = {};
    const inner::scrub_guard d_guard(d, sizeof(d));
    scalar_to_fixed(scalar_, context, d);
    inner::ct_point point;
    scalar_multiply(point, d, context.generator, context);
    uint32_t x[ct_limbs] = {};
    uint32_t y[ct_limbs] = {};
    affine_from_jacobian(point, context, x, y);
    ec_public_key result;
    field_to_bigint(result.x_, x, context);
    field_to_bigint(result.y_, y, context);
    result.curve_ = curve_;
    result.valid_ = true;
    return result;
}

ecdsa_signature ec_private_key::sign(const_byte_view digest) const {
    if (!is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("EC private key is invalid"));
    }
    const curve_params& cp = params_for(curve_);
    const inner::ct_curve_context& context = ct_params_for(curve_);
    uint32_t e[ct_limbs] = {};
    uint32_t d[ct_limbs] = {};
    const inner::scrub_guard d_guard(d, sizeof(d));
    digest_to_scalar(e, digest, context);
    scalar_to_fixed(scalar_, context, d);
    rfc6979_generator generator(cp, context, d, digest);
    while (true) {
        const bigint k = generator.next();
        uint32_t k_fixed[ct_limbs] = {};
        const inner::scrub_guard k_fixed_guard(k_fixed, sizeof(k_fixed));
        scalar_to_fixed(k, context, k_fixed);
        inner::ct_point point;
        scalar_multiply(point, k_fixed, context.generator, context);
        uint32_t x[ct_limbs] = {};
        uint32_t y[ct_limbs] = {};
        affine_from_jacobian(point, context, x, y);
        uint32_t r[ct_limbs] = {};
        reduce_field_to_scalar(r, x, context);
        uint32_t k_inverse[ct_limbs] = {};
        const inner::scrub_guard k_inverse_guard(k_inverse, sizeof(k_inverse));
        inner::ct_mod_inverse_prime(k_inverse, k_fixed, context.order);
        uint32_t rd[ct_limbs] = {};
        const inner::scrub_guard rd_guard(rd, sizeof(rd));
        scalar_product(rd, r, d, context.order);
        uint32_t sum[ct_limbs] = {};
        const inner::scrub_guard sum_guard(sum, sizeof(sum));
        inner::ct_mod_add(sum, e, rd, context.order);
        uint32_t s[ct_limbs] = {};
        const inner::scrub_guard s_guard(s, sizeof(s));
        scalar_product(s, k_inverse, sum, context.order);

        // RFC 6979 requires a single rejection iteration when either r or s is zero. Both components are always computed,
        // leaving one secret-dependent rejection branch instead of two and preserving the retry sequence.
        // The branch remains because a rejected signature must advance the HMAC state and try another nonce;
        // see audit R-04 for the residual risk.
        const uint32_t r_zero = inner::ct_nonzero(r, context.order.count) ^ 1U;
        const uint32_t s_zero = inner::ct_nonzero(s, context.order.count) ^ 1U;

        if ((r_zero | s_zero) != 0) {
            generator.reject();
            continue;
        }
        ecdsa_signature signature;
        scalar_to_bigint(signature.r, r, context);
        scalar_to_bigint(signature.s, s, context);
        return signature;
    }
}

byte_vector ec_private_key::sign_der(const_byte_view digest) const {
    const ecdsa_signature signature = sign(digest);
    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(signature.r);
    writer.write_integer(signature.s);
    writer.end_sequence();
    return writer.finish();
}

byte_vector ec_private_key::exchange(const ec_public_key& peer) const {
    if (!valid_ || !peer.valid_ || peer.curve_ != curve_) {
        NEFORCE_THROW_EXCEPTION(value_exception("ECDH curve mismatch or invalid key"));
    }
    const inner::ct_curve_context& context = ct_params_for(curve_);
    uint32_t d[ct_limbs] = {};
    const inner::scrub_guard d_guard(d, sizeof(d));
    scalar_to_fixed(scalar_, context, d);
    inner::ct_point peer_point;
    point_from_public(peer.x_, peer.y_, context, peer_point);
    inner::ct_point point;
    scalar_multiply(point, d, peer_point, context);
    uint32_t x[ct_limbs] = {};
    uint32_t y[ct_limbs] = {};
    const inner::scrub_guard x_guard(x, sizeof(x));
    affine_from_jacobian(point, context, x, y);
    byte_vector result(context.field_bytes, 0);
    inner::ct_to_bytes(result.data(), result.size(), x, context.field.count);
    return result;
}

NEFORCE_END_NAMESPACE__
