#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/digest.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bigint hex_to_bigint(const char* hex) {
        byte_vector bytes;
        size_t length = 0;
        while (hex[length] != '\0') {
            ++length;
        }
        for (size_t i = 0; i + 1 < length; i += 2) {
            auto digit = [](const char c) -> byte_t {
                return static_cast<byte_t>(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
            };
            bytes.push_back(static_cast<byte_t>((digit(hex[i]) << 4) | digit(hex[i + 1])));
        }
        return bigint::from_bytes(bytes.view());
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

    const curve_params& params_for(const ec_curve curve) {
        static const curve_params p256 = make_p256();
        static const curve_params p384 = make_p384();
        static const curve_params p521 = make_p521();
        switch (curve) {
            case ec_curve::secp384r1:
                return p384;
            case ec_curve::secp521r1:
                return p521;
            default:
                return p256;
        }
    }

    bigint field_neg(const bigint& value, const bigint& p) { return p.mod_sub(value, p); }

    struct jacobian_point {
        bigint x;
        bigint y;
        bigint z;
    };

    jacobian_point point_from_affine(const bigint& x, const bigint& y) { return {x, y, bigint(1)}; }

    bool is_infinity(const jacobian_point& point) { return point.z.is_zero(); }

    jacobian_point point_double(const jacobian_point& point, const bigint& p) {
        if (is_infinity(point)) {
            return point;
        }
        const bigint delta = point.z.mod_mul(point.z, p);
        const bigint gamma = point.y.mod_mul(point.y, p);
        const bigint beta = point.x.mod_mul(gamma, p);
        const bigint alpha = point.x.mod_sub(delta, p).mod_mul(point.x.mod_add(delta, p), p);
        const bigint alpha3 = alpha.mod_add(alpha.mod_add(alpha, p), p);
        const bigint beta4 = beta.mod_add(beta, p).mod_add(beta.mod_add(beta, p), p);
        const bigint beta8 = beta4.mod_add(beta4, p);
        const bigint x3 = alpha3.mod_mul(alpha3, p).mod_sub(beta8, p);
        const bigint z3 =
                point.y.mod_add(point.z, p).mod_mul(point.y.mod_add(point.z, p), p).mod_sub(gamma, p).mod_sub(delta, p);
        const bigint gamma2 = gamma.mod_mul(gamma, p);
        const bigint gamma8 = gamma2.mod_add(gamma2, p)
                                      .mod_add(gamma2.mod_add(gamma2, p), p)
                                      .mod_add(gamma2.mod_add(gamma2, p), p)
                                      .mod_add(gamma2.mod_add(gamma2, p), p);
        const bigint y3 = alpha3.mod_mul(beta4.mod_sub(x3, p), p).mod_sub(gamma8, p);
        return {x3, y3, z3};
    }

    jacobian_point point_add(const jacobian_point& lhs, const jacobian_point& rhs, const bigint& p) {
        if (is_infinity(lhs)) {
            return rhs;
        }
        if (is_infinity(rhs)) {
            return lhs;
        }
        const bigint z1z1 = lhs.z.mod_mul(lhs.z, p);
        const bigint z2z2 = rhs.z.mod_mul(rhs.z, p);
        const bigint u1 = lhs.x.mod_mul(z2z2, p);
        const bigint u2 = rhs.x.mod_mul(z1z1, p);
        const bigint s1 = lhs.y.mod_mul(rhs.z, p).mod_mul(z2z2, p);
        const bigint s2 = rhs.y.mod_mul(lhs.z, p).mod_mul(z1z1, p);
        const bigint h = u2.mod_sub(u1, p);
        const bigint r = s2.mod_sub(s1, p);
        if (h.is_zero()) {
            if (r.is_zero()) {
                return point_double(lhs, p);
            }
            return {bigint(0), bigint(0), bigint(0)};
        }
        const bigint hh = h.mod_mul(h, p);
        const bigint hhh = h.mod_mul(hh, p);
        const bigint v = u1.mod_mul(hh, p);
        const bigint x3 = r.mod_mul(r, p).mod_sub(hhh, p).mod_sub(v.mod_add(v, p), p);
        const bigint y3 = r.mod_mul(v.mod_sub(x3, p), p).mod_sub(s1.mod_mul(hhh, p), p);
        const bigint z3 = lhs.z.mod_mul(rhs.z, p).mod_mul(h, p);
        return {x3, y3, z3};
    }

    jacobian_point point_select(const jacobian_point& lhs, const jacobian_point& rhs, const bool condition) {
        jacobian_point result{lhs.x, lhs.y, lhs.z};
        result.x.conditional_assign(rhs.x, condition);
        result.y.conditional_assign(rhs.y, condition);
        result.z.conditional_assign(rhs.z, condition);
        return result;
    }

    jacobian_point scalar_multiply(const bigint& scalar, const jacobian_point& base, const bigint& p,
                                   const size_t bits) {
        jacobian_point r0{bigint(0), bigint(0), bigint(0)};
        jacobian_point r1 = base;
        for (size_t i = bits; i-- > 0;) {
            const jacobian_point doubled0 = point_double(r0, p);
            const jacobian_point doubled1 = point_double(r1, p);
            const jacobian_point sum = point_add(r0, r1, p);
            const bool bit = scalar.bit(i);
            r0 = point_select(doubled0, sum, bit);
            r1 = point_select(sum, doubled1, bit);
        }
        return r0;
    }

    bool affine_from_jacobian(const jacobian_point& point, const bigint& p, bigint& x, bigint& y) {
        if (is_infinity(point)) {
            return false;
        }
        const bigint z_inverse = point.z.mod_exp(p.sub(bigint(2)), p);
        const bigint z_inverse2 = z_inverse.mod_mul(z_inverse, p);
        x = point.x.mod_mul(z_inverse2, p);
        y = point.y.mod_mul(z_inverse2.mod_mul(z_inverse, p), p);
        return true;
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

    bool curve_from_oid(const oid& value, ec_curve& curve) {
        static const byte_t p256_oid[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07};
        static const byte_t p384_oid[] = {0x2B, 0x81, 0x04, 0x00, 0x22};
        static const byte_t p521_oid[] = {0x2B, 0x81, 0x04, 0x00, 0x23};
        const const_byte_view encoded = value.encoded();
        auto matches = [&encoded](const byte_t* expected, const size_t length) {
            if (encoded.size() != length) {
                return false;
            }
            for (size_t i = 0; i < length; ++i) {
                if (encoded[i] != expected[i]) {
                    return false;
                }
            }
            return true;
        };
        if (matches(p256_oid, sizeof(p256_oid))) {
            curve = ec_curve::secp256r1;
            return true;
        }
        if (matches(p384_oid, sizeof(p384_oid))) {
            curve = ec_curve::secp384r1;
            return true;
        }
        if (matches(p521_oid, sizeof(p521_oid))) {
            curve = ec_curve::secp521r1;
            return true;
        }
        return false;
    }

    bool next_tlv(const_byte_view data, size_t& offset, byte_t& tag, const_byte_view& content) {
        if (offset >= data.size()) {
            return false;
        }
        tag = data[offset++];
        if (offset >= data.size()) {
            return false;
        }
        const byte_t first = data[offset++];
        size_t length = 0;
        if (first < 0x80) {
            length = first;
        } else {
            const size_t count = first & 0x7F;
            if (count == 0 || count > 4 || offset + count > data.size()) {
                return false;
            }
            for (size_t i = 0; i < count; ++i) {
                length = (length << 8) | data[offset++];
            }
        }
        if (offset + length > data.size()) {
            return false;
        }
        content = const_byte_view(data.data() + offset, length);
        offset += length;
        return true;
    }

    byte_vector hash_bytes(const digest_algorithm algorithm, const_byte_view data) {
        switch (algorithm) {
            case digest_algorithm::sha384:
                return SHA384::hash(data);
            case digest_algorithm::sha512:
                return SHA512::hash(data);
            default:
                return SHA256::hash(data);
        }
    }

    byte_vector hmac_bytes(const digest_algorithm algorithm, const_byte_view key, const_byte_view data) {
        const size_t block_size = algorithm == digest_algorithm::sha256 ? 64 : 128;
        byte_vector normalized =
                key.size() > block_size ? hash_bytes(algorithm, key) : byte_vector(key.data(), key.size());
        normalized.resize(block_size, 0);
        byte_vector inner;
        inner.reserve(block_size + data.size());
        for (const byte_t byte: normalized) {
            inner.push_back(static_cast<byte_t>(byte ^ 0x36));
        }
        for (size_t i = 0; i < data.size(); ++i) {
            inner.push_back(data[i]);
        }
        const byte_vector inner_hash = hash_bytes(algorithm, inner.view());
        byte_vector outer;
        outer.reserve(block_size + inner_hash.size());
        for (const byte_t byte: normalized) {
            outer.push_back(static_cast<byte_t>(byte ^ 0x5C));
        }
        for (const byte_t byte: inner_hash) {
            outer.push_back(byte);
        }
        return hash_bytes(algorithm, outer.view());
    }

    void append_bytes(byte_vector& target, const_byte_view data) {
        for (size_t i = 0; i < data.size(); ++i) {
            target.push_back(data[i]);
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

    class rfc6979_generator {
    public:
        rfc6979_generator(const curve_params& cp, const bigint& private_key, const_byte_view digest) :
        cp_(cp),
        algorithm_(default_digest(cp.curve)),
        rlen_((cp.n.bit_length() + 7) / 8),
        v_(digest_size(algorithm_), 0x01),
        k_(digest_size(algorithm_), 0x00) {
            const bigint z = bits_to_int(digest, cp.n.bit_length()).mod(cp.n);
            const byte_vector x = private_key.to_bytes(rlen_, true);
            const byte_vector z_bytes = z.to_bytes(rlen_, true);
            byte_vector seed = v_;
            seed.push_back(0x00);
            append_bytes(seed, const_byte_view(x.data(), x.size()));
            append_bytes(seed, const_byte_view(z_bytes.data(), z_bytes.size()));
            k_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()),
                            const_byte_view(seed.data(), seed.size()));
            v_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()), const_byte_view(v_.data(), v_.size()));
            seed = v_;
            seed.push_back(0x01);
            append_bytes(seed, const_byte_view(x.data(), x.size()));
            append_bytes(seed, const_byte_view(z_bytes.data(), z_bytes.size()));
            k_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()),
                            const_byte_view(seed.data(), seed.size()));
            v_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()), const_byte_view(v_.data(), v_.size()));
        }

        bigint next() {
            while (true) {
                byte_vector candidate;
                while (candidate.size() < rlen_) {
                    v_ = hmac_bytes(algorithm_, const_byte_view(k_.data(), k_.size()),
                                    const_byte_view(v_.data(), v_.size()));
                    append_bytes(candidate, const_byte_view(v_.data(), v_.size()));
                }
                const bigint value = bits_to_int(const_byte_view(candidate.data(), rlen_), cp_.n.bit_length());
                if (!value.is_zero() && value.compare(cp_.n) < 0) {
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
        }

    private:
        const curve_params& cp_;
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
        auto curve = ec_curve::secp256r1;
        if (!curve_from_oid(*value, curve)) {
            return none;
        }
        return curve;
    }

    optional<ec_curve> curve_from_sec1_parameters(const_byte_view remaining) {
        size_t offset = 0;
        byte_t tag = 0;
        const_byte_view content;
        if (!next_tlv(remaining, offset, tag, content)) {
            return none;
        }
        if (tag != 0xA0) {
            return none;
        }
        size_t inner_offset = 0;
        byte_t inner_tag = 0;
        const_byte_view oid_value;
        if (!next_tlv(content, inner_offset, inner_tag, oid_value) || inner_tag != 0x06) {
            return none;
        }
        const optional<oid> value = oid::parse(oid_value);
        if (!value) {
            return none;
        }
        auto curve = ec_curve::secp256r1;
        if (!curve_from_oid(*value, curve)) {
            return none;
        }
        return curve;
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
        if (!reader.next(version) || version.tag != asn1_tag::integer || version.value.size() != 1) {
            return none;
        }
        asn1_element key;
        if (!reader.next(key) || key.tag != asn1_tag::octet_string) {
            return none;
        }
        if (!known_curve) {
            known_curve = curve_from_sec1_parameters(reader.remaining());
        }
        if (!known_curve) {
            return none;
        }
        const curve_params& cp = params_for(*known_curve);
        const bigint scalar = bigint::from_bytes(key.value);
        if (scalar.is_zero() || scalar.compare(cp.n) >= 0) {
            return none;
        }
        return private_material{*known_curve, scalar};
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
        static const byte_t ec_public_key_oid[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01};
        bool is_ec = algorithm_oid.value.size() == sizeof(ec_public_key_oid);
        if (is_ec) {
            for (size_t i = 0; i < sizeof(ec_public_key_oid); ++i) {
                if (algorithm_oid.value[i] != ec_public_key_oid[i]) {
                    is_ec = false;
                    break;
                }
            }
        }
        if (!is_ec) {
            return none;
        }
        asn1_element curve_element;
        if (!reader.next(curve_element)) {
            return none;
        }
        const optional<ec_curve> curve = parse_curve_oid(curve_element);
        if (!curve) {
            return none;
        }
        if (!reader.leave()) {
            return none;
        }
        asn1_element key{};
        if (!reader.next(key) || key.tag != asn1_tag::octet_string) {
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
        if (!reader.next(first)) {
            return sequence_kind::sec1;
        }
        return first.tag == asn1_tag::sequence ? sequence_kind::pkcs8 : sequence_kind::sec1;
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
        bigint y = rhs.mod_exp(exponent, cp.p);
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
    const byte_vector x = x_.to_bytes(cp.field_bytes);
    const byte_vector y = y_.to_bytes(cp.field_bytes);
    for (const byte_t byte: x) {
        result.push_back(byte);
    }
    for (const byte_t byte: y) {
        result.push_back(byte);
    }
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
    const bigint e = bits_to_int(digest, cp.n.bit_length()).mod(cp.n);
    const bigint w = signature.s.mod_exp(cp.n.sub(bigint(2)), cp.n);
    const bigint u1 = e.mod_mul(w, cp.n);
    const bigint u2 = signature.r.mod_mul(w, cp.n);
    const jacobian_point base = point_from_affine(cp.gx, cp.gy);
    const jacobian_point public_point = point_from_affine(x_, y_);
    const size_t bits = cp.n.bit_length();
    const jacobian_point p1 = scalar_multiply(u1, base, cp.p, bits);
    const jacobian_point p2 = scalar_multiply(u2, public_point, cp.p, bits);
    const jacobian_point sum = point_add(p1, p2, cp.p);
    bigint x;
    bigint y;
    if (!affine_from_jacobian(sum, cp.p, x, y)) {
        return false;
    }
    return x.mod(cp.n).compare(signature.r) == 0;
}

ec_private_key::ec_private_key() noexcept = default;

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
    const size_t length = (cp.n.bit_length() + 7) / 8;
    secret generator;
    while (true) {
        byte_vector bytes(length, 0);
        for (size_t i = 0; i < length; ++i) {
            bytes[i] = static_cast<byte_t>(generator());
        }
        bytes[0] &= static_cast<byte_t>(0x7F);
        const bigint candidate = bigint::from_bytes(bytes.view());
        if (!candidate.is_zero() && candidate.compare(cp.n) < 0) {
            ec_private_key result;
            result.curve_ = curve;
            result.scalar_ = candidate;
            result.valid_ = true;
            return result;
        }
    }
}

bool ec_private_key::is_valid() const noexcept { return valid_; }

ec_curve ec_private_key::curve() const noexcept { return curve_; }

ec_public_key ec_private_key::public_key() const {
    const curve_params& cp = params_for(curve_);
    const jacobian_point base = point_from_affine(cp.gx, cp.gy);
    const jacobian_point point = scalar_multiply(scalar_, base, cp.p, cp.n.bit_length());
    bigint x;
    bigint y;
    affine_from_jacobian(point, cp.p, x, y);
    ec_public_key result;
    result.curve_ = curve_;
    result.x_ = x;
    result.y_ = y;
    result.valid_ = true;
    return result;
}

ecdsa_signature ec_private_key::sign(const_byte_view digest) const {
    const curve_params& cp = params_for(curve_);
    const bigint e = bits_to_int(digest, cp.n.bit_length()).mod(cp.n);
    rfc6979_generator generator(cp, scalar_, digest);
    const jacobian_point base = point_from_affine(cp.gx, cp.gy);
    while (true) {
        const bigint k = generator.next();
        const jacobian_point point = scalar_multiply(k, base, cp.p, cp.n.bit_length());
        bigint x;
        bigint y;
        if (!affine_from_jacobian(point, cp.p, x, y)) {
            generator.reject();
            continue;
        }
        const bigint r = x.mod(cp.n);
        if (r.is_zero()) {
            generator.reject();
            continue;
        }
        const bigint k_inverse = k.mod_exp(cp.n.sub(bigint(2)), cp.n);
        const bigint s = k_inverse.mod_mul(e.mod_add(r.mod_mul(scalar_, cp.n), cp.n), cp.n);
        if (s.is_zero()) {
            generator.reject();
            continue;
        }
        return {r, s};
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
    const curve_params& cp = params_for(curve_);
    const jacobian_point peer_point = point_from_affine(peer.x_, peer.y_);
    const jacobian_point point = scalar_multiply(scalar_, peer_point, cp.p, cp.n.bit_length());
    bigint x;
    bigint y;
    if (!affine_from_jacobian(point, cp.p, x, y)) {
        NEFORCE_THROW_EXCEPTION(value_exception("ECDH shared secret is the point at infinity"));
    }
    return x.to_bytes(cp.field_bytes);
}

NEFORCE_END_NAMESPACE__
