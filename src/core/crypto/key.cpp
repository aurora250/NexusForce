#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr byte_t OID_RSA_ENCRYPTION[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01};
    constexpr byte_t OID_EC_PUBLIC_KEY[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01};
    constexpr byte_t OID_ED25519[] = {0x2B, 0x65, 0x70};
    constexpr byte_t OID_P256[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07};
    constexpr byte_t OID_P384[] = {0x2B, 0x81, 0x04, 0x00, 0x22};
    constexpr byte_t OID_P521[] = {0x2B, 0x81, 0x04, 0x00, 0x23};

    bool view_equals(const const_byte_view value, const byte_t* expected, const size_t length) {
        if (value.size() != length) {
            return false;
        }
        for (size_t i = 0; i < length; ++i) {
            if (value[i] != expected[i]) {
                return false;
            }
        }
        return true;
    }

    optional<ec_curve> curve_from_oid(const const_byte_view value) {
        if (view_equals(value, OID_P256, sizeof(OID_P256))) {
            return ec_curve::secp256r1;
        }
        if (view_equals(value, OID_P384, sizeof(OID_P384))) {
            return ec_curve::secp384r1;
        }
        if (view_equals(value, OID_P521, sizeof(OID_P521))) {
            return ec_curve::secp521r1;
        }
        return none;
    }

    byte_vector digest_message(const digest_algorithm algorithm, const_byte_view message) {
        switch (algorithm) {
            case digest_algorithm::sha1:
                return SHA1::hash(message);
            case digest_algorithm::sha384:
                return SHA384::hash(message);
            case digest_algorithm::sha512:
                return SHA512::hash(message);
            default:
                return SHA256::hash(message);
        }
    }

    optional<ec_curve> curve_for_signature(const signature_algorithm algorithm) {
        switch (algorithm) {
            case signature_algorithm::ecdsa_secp256r1_sha256:
                return ec_curve::secp256r1;
            case signature_algorithm::ecdsa_secp384r1_sha384:
                return ec_curve::secp384r1;
            case signature_algorithm::ecdsa_secp521r1_sha512:
                return ec_curve::secp521r1;
            default:
                return none;
        }
    }

    optional<public_key> parse_spki(const_byte_view spki) {
        der_reader reader(spki);
        asn1_element top{};
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return none;
        }
        asn1_element algorithm{};
        if (!reader.next(algorithm) || algorithm.tag != asn1_tag::sequence || !reader.enter(algorithm)) {
            return none;
        }
        asn1_element algorithm_oid{};
        if (!reader.next(algorithm_oid) || algorithm_oid.tag != asn1_tag::oid) {
            return none;
        }
        if (view_equals(algorithm_oid.value, OID_RSA_ENCRYPTION, sizeof(OID_RSA_ENCRYPTION))) {
            asn1_element parameters{};
            if (reader.next(parameters) && parameters.tag != asn1_tag::null_value) {
                return none;
            }
            if (!reader.leave()) {
                return none;
            }
            asn1_element bit_string{};
            if (!reader.next(bit_string) || bit_string.tag != asn1_tag::bit_string || bit_string.value.empty() ||
                bit_string.value[0] != 0) {
                return none;
            }
            const optional<rsa_public_key> key =
                    rsa_public_key::parse(const_byte_view(bit_string.value.data() + 1, bit_string.value.size() - 1));
            if (!key) {
                return none;
            }
            return public_key::from_rsa(*key);
        }
        if (view_equals(algorithm_oid.value, OID_EC_PUBLIC_KEY, sizeof(OID_EC_PUBLIC_KEY))) {
            asn1_element curve_element{};
            if (!reader.next(curve_element) || curve_element.tag != asn1_tag::oid) {
                return none;
            }
            const optional<ec_curve> curve = curve_from_oid(curve_element.value);
            if (!curve || !reader.leave()) {
                return none;
            }
            asn1_element bit_string{};
            if (!reader.next(bit_string) || bit_string.tag != asn1_tag::bit_string || bit_string.value.empty() ||
                bit_string.value[0] != 0) {
                return none;
            }
            const optional<ec_public_key> key = ec_public_key::parse(
                    *curve, const_byte_view(bit_string.value.data() + 1, bit_string.value.size() - 1));
            if (!key) {
                return none;
            }
            return public_key::from_ec(*key);
        }
        if (view_equals(algorithm_oid.value, OID_ED25519, sizeof(OID_ED25519))) {
            if (!reader.leave()) {
                return none;
            }
            asn1_element bit_string{};
            if (!reader.next(bit_string) || bit_string.tag != asn1_tag::bit_string || bit_string.value.size() != 33 ||
                bit_string.value[0] != 0) {
                return none;
            }
            ed25519_public_key raw{};
            for (size_t i = 0; i < 32; ++i) {
                raw[i] = bit_string.value[i + 1];
            }
            return public_key::from_ed25519(raw);
        }
        return none;
    }

    bool integer_to_bigint(const asn1_element& element, bigint& value) {
        if (element.tag != asn1_tag::integer || element.value.empty()) {
            return false;
        }
        if ((element.value[0] & 0x80) != 0) {
            return false;
        }
        value = bigint::from_bytes(element.value);
        return true;
    }

    bool der_decode_signature(const_byte_view der, ecdsa_signature& signature) {
        der_reader reader(der);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        asn1_element r;
        asn1_element s;
        if (!reader.next(r) || !reader.next(s)) {
            return false;
        }
        if (!integer_to_bigint(r, signature.r) || !integer_to_bigint(s, signature.s)) {
            return false;
        }
        if (!reader.leave() || !reader.empty()) {
            return false;
        }
        return true;
    }

    struct private_material {
        public_key::algorithm type;
        optional<rsa_private_key> rsa;
        optional<ec_private_key> ec;
        optional<ed25519_private_key> ed;
    };

    optional<private_material> parse_pkcs8_private(const_byte_view der) {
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
        if (view_equals(algorithm_oid.value, OID_RSA_ENCRYPTION, sizeof(OID_RSA_ENCRYPTION))) {
            asn1_element parameters;
            if (reader.next(parameters) && parameters.tag != asn1_tag::null_value) {
                return none;
            }
            if (!reader.leave()) {
                return none;
            }
            asn1_element inner;
            if (!reader.next(inner) || inner.tag != asn1_tag::octet_string) {
                return none;
            }
            const optional<rsa_private_key> key = rsa_private_key::parse(inner.value);
            if (!key) {
                return none;
            }
            return private_material{public_key::algorithm::rsa, *key, none, none};
        }
        if (view_equals(algorithm_oid.value, OID_EC_PUBLIC_KEY, sizeof(OID_EC_PUBLIC_KEY))) {
            asn1_element curve_element;
            if (!reader.next(curve_element) || curve_element.tag != asn1_tag::oid) {
                return none;
            }
            const optional<ec_curve> curve = curve_from_oid(curve_element.value);
            if (!curve || !reader.leave()) {
                return none;
            }
            asn1_element inner;
            if (!reader.next(inner) || inner.tag != asn1_tag::octet_string) {
                return none;
            }
            optional<ec_private_key> key = ec_private_key::parse(inner.value);
            if (!key) {
                key = ec_private_key::parse(inner.value, *curve);
            }
            if (!key) {
                return none;
            }
            return private_material{public_key::algorithm::ec, none, *key, none};
        }
        if (view_equals(algorithm_oid.value, OID_ED25519, sizeof(OID_ED25519))) {
            if (!reader.leave()) {
                return none;
            }
            asn1_element inner;
            if (!reader.next(inner) || inner.tag != asn1_tag::octet_string) {
                return none;
            }
            const_byte_view raw = inner.value;
            if (raw.size() == 34 && raw[0] == 0x04 && raw[1] == 0x20) {
                raw = const_byte_view(raw.data() + 2, 32);
            }
            if (raw.size() != 32) {
                return none;
            }
            ed25519_private_key seed;
            for (size_t i = 0; i < 32; ++i) {
                seed[i] = raw[i];
            }
            return private_material{public_key::algorithm::ed25519, none, none, seed};
        }
        return none;
    }

    optional<private_material> parse_legacy_private(const_byte_view der) {
        der_reader reader(der);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return none;
        }
        asn1_element version;
        if (!reader.next(version) || version.tag != asn1_tag::integer) {
            return none;
        }
        asn1_element second;
        if (!reader.next(second)) {
            return none;
        }
        if (second.tag == asn1_tag::integer) {
            const optional<rsa_private_key> key = rsa_private_key::parse(der);
            if (!key) {
                return none;
            }
            return private_material{public_key::algorithm::rsa, *key, none, none};
        }
        if (second.tag == asn1_tag::octet_string) {
            const optional<ec_private_key> key = ec_private_key::parse(der);
            if (!key) {
                return none;
            }
            return private_material{public_key::algorithm::ec, none, *key, none};
        }
        return none;
    }
} // namespace


public_key::public_key() noexcept = default;

optional<public_key> public_key::parse(const_byte_view spki) { return parse_spki(spki); }

optional<public_key> public_key::from_rsa(const rsa_public_key& key) {
    if (!key.is_valid()) {
        return none;
    }
    public_key result;
    result.type_ = algorithm::rsa;
    result.rsa_ = key;
    return result;
}

optional<public_key> public_key::from_ec(const ec_public_key& key) {
    if (!key.is_valid()) {
        return none;
    }
    public_key result;
    result.type_ = algorithm::ec;
    result.ec_ = key;
    return result;
}

optional<public_key> public_key::from_ed25519(const ed25519_public_key& key) {
    public_key result;
    result.type_ = algorithm::ed25519;
    result.ed_ = key;
    return result;
}

bool public_key::is_valid() const noexcept {
    switch (type_) {
        case algorithm::rsa:
            return rsa_.has_value();
        case algorithm::ec:
            return ec_.has_value();
        case algorithm::ed25519:
            return ed_.has_value();
    }
    return false;
}

public_key::algorithm public_key::type() const noexcept { return type_; }

optional<rsa_public_key> public_key::as_rsa() const { return rsa_; }

optional<ec_public_key> public_key::as_ec() const { return ec_; }

optional<ed25519_public_key> public_key::as_ed25519() const { return ed_; }

bool public_key::verify(const signature_algorithm algorithm, const_byte_view message, const_byte_view signature) const {
    const signature_traits traits = signature_algorithm_traits(algorithm);
    if (!is_valid()) {
        return false;
    }
    if (type_ == algorithm::ed25519) {
        return algorithm == signature_algorithm::ed25519 && ed_.has_value() &&
               ed25519::verify(*ed_, message, signature);
    }
    const byte_vector digest = digest_message(traits.digest, message);
    if (type_ == algorithm::rsa) {
        if (!rsa_.has_value()) {
            return false;
        }
        if (traits.requires_pss) {
            return rsa_->verify_pss(traits.digest, digest.view(), signature, digest_size(traits.digest));
        }
        return rsa_->verify_pkcs1(traits.digest, digest.view(), signature);
    }
    if (type_ == algorithm::ec) {
        const optional<ec_curve> curve = curve_for_signature(algorithm);
        if (!curve || !ec_.has_value() || ec_->curve() != *curve) {
            return false;
        }
        ecdsa_signature components;
        if (!der_decode_signature(signature, components)) {
            return false;
        }
        return ec_->verify(digest.view(), components);
    }
    return false;
}

private_key::private_key() noexcept = default;

private_key::~private_key() = default;

private_key::private_key(private_key&& other) noexcept = default;

private_key& private_key::operator=(private_key&& other) noexcept = default;

optional<private_key> private_key::parse(const_byte_view der) {
    optional<private_material> material = parse_pkcs8_private(der);
    if (!material) {
        material = parse_legacy_private(der);
    }
    if (!material) {
        return none;
    }
    private_key result;
    result.type_ = material->type;
    result.rsa_ = material->rsa;
    result.ec_ = material->ec;
    result.ed_ = material->ed;
    return result;
}

optional<private_key> private_key::parse_pem(const string_view pem) {
    const optional<pem_block> block = pem_decode(pem);
    if (!block) {
        return none;
    }
    return parse(const_byte_view(block->der.data(), block->der.size()));
}

bool private_key::is_valid() const noexcept {
    switch (type_) {
        case public_key::algorithm::rsa:
            return rsa_.has_value() && rsa_->is_valid();
        case public_key::algorithm::ec:
            return ec_.has_value() && ec_->is_valid();
        case public_key::algorithm::ed25519:
            return ed_.has_value();
    }
    return false;
}

public_key::algorithm private_key::type() const noexcept { return type_; }

public_key private_key::corresponding_public_key() const {
    switch (type_) {
        case public_key::algorithm::rsa:
            return rsa_.has_value() ? *public_key::from_rsa(rsa_->public_key()) : public_key();
        case public_key::algorithm::ec:
            return ec_.has_value() ? *public_key::from_ec(ec_->public_key()) : public_key();
        case public_key::algorithm::ed25519:
            return ed_.has_value() ? *public_key::from_ed25519(ed25519::public_from_private(*ed_)) : public_key();
    }
    return public_key();
}

byte_vector private_key::sign(const signature_algorithm algorithm, const_byte_view message) const {
    const signature_traits traits = signature_algorithm_traits(algorithm);
    if (type_ == public_key::algorithm::ed25519) {
        if (algorithm != signature_algorithm::ed25519 || !ed_.has_value()) {
            NEFORCE_THROW_EXCEPTION(value_exception("signature algorithm does not match an Ed25519 key"));
        }
        const array<byte_t, 64> signature = ed25519::sign(*ed_, message);
        return byte_vector(signature.data(), signature.size());
    }
    const byte_vector digest = digest_message(traits.digest, message);
    if (type_ == public_key::algorithm::rsa) {
        if (!rsa_.has_value()) {
            NEFORCE_THROW_EXCEPTION(value_exception("RSA private key is not initialized"));
        }
        if (traits.requires_pss) {
            return rsa_->sign_pss(traits.digest, digest.view(), digest_size(traits.digest));
        }
        return rsa_->sign_pkcs1(traits.digest, digest.view());
    }
    if (type_ == public_key::algorithm::ec) {
        const optional<ec_curve> curve = curve_for_signature(algorithm);
        if (!curve || !ec_.has_value() || ec_->curve() != *curve) {
            NEFORCE_THROW_EXCEPTION(value_exception("signature algorithm does not match the EC key curve"));
        }
        return ec_->sign_der(digest.view());
    }
    NEFORCE_THROW_EXCEPTION(value_exception("unsupported private key type"));
}

NEFORCE_END_NAMESPACE__
