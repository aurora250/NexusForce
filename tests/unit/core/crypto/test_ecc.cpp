#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
#include <helper/crypto.hpp>
using namespace test;
using namespace neforce;

namespace {
    string_view curve_name(ec_curve curve) noexcept {
        switch (curve) {
            case ec_curve::secp384r1:
                return "secp384r1";
            case ec_curve::secp521r1:
                return "secp521r1";
            default:
                return "secp256r1";
        }
    }

    size_t field_bytes(ec_curve curve) noexcept {
        switch (curve) {
            case ec_curve::secp384r1:
                return 48;
            case ec_curve::secp521r1:
                return 66;
            default:
                return 32;
        }
    }

    byte_vector ecc_hex(const char* text) { return from_hex(string_view(text)).value(); }

    byte_vector ecc_tlv(const byte_t tag, const byte_vector& content) {
        byte_vector result;
        result.push_back(tag);
        if (content.size() < 0x80) {
            result.push_back(static_cast<byte_t>(content.size()));
        } else if (content.size() <= 0xFF) {
            result.push_back(0x81);
            result.push_back(static_cast<byte_t>(content.size()));
        } else {
            result.push_back(0x82);
            result.push_back(static_cast<byte_t>(content.size() >> 8));
            result.push_back(static_cast<byte_t>(content.size() & 0xFF));
        }
        result.insert(result.end(), content.begin(), content.end());
        return result;
    }

    void ecc_append(byte_vector& target, const byte_vector& source) {
        target.insert(target.end(), source.begin(), source.end());
    }

    const byte_vector& ecc_oid_ec_public() {
        static const byte_vector value = ecc_hex("2a8648ce3d0201");
        return value;
    }
    const byte_vector& ecc_oid_p256() {
        static const byte_vector value = ecc_hex("2a8648ce3d030107");
        return value;
    }
    const byte_vector& ecc_oid_p384() {
        static const byte_vector value = ecc_hex("2b81040022");
        return value;
    }
    const byte_vector& ecc_oid_p521() {
        static const byte_vector value = ecc_hex("2b81040023");
        return value;
    }
    const byte_vector& ecc_oid_unknown() {
        static const byte_vector value = ecc_hex("2b81040099");
        return value;
    }
    const byte_vector& ecc_oid_rsa() {
        static const byte_vector value = ecc_hex("2a864886f70d010101");
        return value;
    }

    byte_vector ecc_oid(const byte_vector& encoded) { return ecc_tlv(0x06, encoded); }
    byte_vector ecc_integer(const byte_t value) { return ecc_tlv(0x02, byte_vector{value}); }

    byte_vector ecc_scalar(const size_t size, const byte_t low = 1) {
        byte_vector scalar(size, 0);
        scalar[size - 1] = low;
        return scalar;
    }

    byte_vector ecc_sec1(const byte_vector& version, const byte_vector& key,
                         const byte_vector& optional_a = byte_vector(), const byte_vector& optional_b = byte_vector()) {
        byte_vector content;
        ecc_append(content, version);
        ecc_append(content, key);
        ecc_append(content, optional_a);
        ecc_append(content, optional_b);
        return ecc_tlv(0x30, content);
    }

    byte_vector ecc_sec1_valid(const size_t size, const byte_vector& optional_a = byte_vector(),
                               const byte_vector& optional_b = byte_vector(), const byte_t low = 1) {
        return ecc_sec1(ecc_integer(1), ecc_tlv(0x04, ecc_scalar(size, low)), optional_a, optional_b);
    }

    byte_vector ecc_parameters(const byte_vector& curve_oid) { return ecc_tlv(0xA0, ecc_oid(curve_oid)); }

    byte_vector ecc_algorithm(const byte_vector& first_oid, const byte_vector& curve_oid,
                              const byte_vector& extra = byte_vector()) {
        byte_vector content;
        ecc_append(content, ecc_oid(first_oid));
        ecc_append(content, ecc_oid(curve_oid));
        ecc_append(content, extra);
        return ecc_tlv(0x30, content);
    }

    byte_vector ecc_pkcs8(const byte_vector& version, const byte_vector& algorithm, const byte_vector& key,
                          const byte_vector& extra = byte_vector()) {
        byte_vector content;
        ecc_append(content, version);
        ecc_append(content, algorithm);
        ecc_append(content, key);
        ecc_append(content, extra);
        return ecc_tlv(0x30, content);
    }

    byte_vector ecc_pkcs8_valid(const size_t size, const byte_vector& curve_oid) {
        return ecc_pkcs8(ecc_integer(0), ecc_algorithm(ecc_oid_ec_public(), curve_oid),
                         ecc_tlv(0x04, ecc_sec1_valid(size)));
    }

    const byte_vector& ecc_curve_oid_for(const ec_curve curve) {
        if (curve == ec_curve::secp384r1) {
            return ecc_oid_p384();
        }
        if (curve == ec_curve::secp521r1) {
            return ecc_oid_p521();
        }
        return ecc_oid_p256();
    }
} // namespace


TEST(EcdsaTest, SignVerifyAcrossCurves) {
    for (ec_curve curve: {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1}) {
        const ec_private_key key = ec_private_key::generate(curve);
        ASSERT_TRUE(key.is_valid()) << curve_name(curve).data();
        const ec_public_key public_key = key.public_key();
        ASSERT_TRUE(public_key.is_valid()) << curve_name(curve).data();
        EXPECT_EQ(public_key.encode().size(), 1 + 2 * field_bytes(curve));
        const byte_vector digest = digest_of("NeForce ECDSA coverage message");
        const ecdsa_signature signature = key.sign(digest.view());
        EXPECT_TRUE(public_key.verify(digest.view(), signature)) << curve_name(curve).data();
        byte_vector tampered(digest.begin(), digest.end());
        tampered[0] = byte_t(tampered[0] ^ 0x01);
        EXPECT_FALSE(public_key.verify(tampered.view(), signature)) << curve_name(curve).data();
        const ecdsa_signature again = key.sign(digest.view());
        EXPECT_EQ(signature.r.compare(again.r), 0) << "RFC 6979 determinism";
        EXPECT_EQ(signature.s.compare(again.s), 0) << "RFC 6979 determinism";
        const byte_vector encoded = key.sign_der(digest.view());
        EXPECT_FALSE(encoded.empty());
        EXPECT_EQ(key.public_key().encode(), public_key.encode());
    }
}

TEST(EcdsaTest, EcdhAgreesAcrossCurves) {
    for (ec_curve curve: {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1}) {
        const ec_private_key alice = ec_private_key::generate(curve);
        const ec_private_key bob = ec_private_key::generate(curve);
        const byte_vector first = alice.exchange(bob.public_key());
        const byte_vector second = bob.exchange(alice.public_key());
        EXPECT_EQ(first.size(), field_bytes(curve));
        EXPECT_EQ(to_hex(first), to_hex(second)) << curve_name(curve).data();
    }
}

TEST(EcdsaTest, RejectsInvalidPointAndSignature) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    byte_vector point = key.public_key().encode();
    EXPECT_TRUE(ec_public_key::parse(ec_curve::secp256r1, point.view()).has_value());
    point[5] = byte_t(point[5] ^ 0x01);
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, point.view()).has_value());
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, byte_vector(10, 0).view()).has_value());
    const byte_vector digest = digest_of("signature range checks");
    const ecdsa_signature valid = key.sign(digest.view());
    ecdsa_signature invalid = valid;
    invalid.r = bigint(0);
    EXPECT_FALSE(key.public_key().verify(digest.view(), invalid));
    invalid = valid;
    invalid.s = bigint(0);
    EXPECT_FALSE(key.public_key().verify(digest.view(), invalid));
}

TEST(EcdsaTest, CompressedPointRoundTrip) {
    for (ec_curve curve: {ec_curve::secp256r1, ec_curve::secp384r1}) {
        const ec_private_key key = ec_private_key::generate(curve);
        const byte_vector uncompressed = key.public_key().encode();
        const size_t size = field_bytes(curve);
        byte_vector compressed;
        compressed.push_back(byte_t(0x02 | (uncompressed[uncompressed.size() - 1] & 1)));
        for (size_t i = 1; i <= size; ++i) {
            compressed.push_back(uncompressed[i]);
        }
        const optional<ec_public_key> parsed = ec_public_key::parse(curve, compressed.view());
        ASSERT_TRUE(parsed.has_value()) << curve_name(curve).data();
        EXPECT_EQ(to_hex(parsed->encode()), to_hex(uncompressed));
    }
}

TEST(EcdsaTest, DerSignatureShape) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    const byte_vector digest = digest_of("der shape");
    const byte_vector der = key.sign_der(digest.view());
    ASSERT_FALSE(der.empty());
    EXPECT_EQ(der[0], 0x30);
    EXPECT_EQ(der[2], 0x02);
}

TEST(EcdsaTest, DefaultPrivateKeyIsRejectedByOperations) {
    const ec_private_key key;
    EXPECT_FALSE(key.is_valid());
    const byte_vector digest = digest_of("invalid private key");
    EXPECT_THROW(static_cast<void>(key.sign(digest.view())), value_exception);
    EXPECT_THROW(static_cast<void>(key.public_key()), value_exception);
    const ec_public_key peer = ec_private_key::generate(ec_curve::secp256r1).public_key();
    EXPECT_THROW(static_cast<void>(key.exchange(peer)), value_exception);
}


TEST(EcdsaTest, RejectsSignatureSequenceWithTrailingElement) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    const optional<public_key> public_value = public_key::from_ec(key.public_key());
    ASSERT_TRUE(public_value.has_value());
    const byte_vector digest = digest_of("der signature trailing element");
    const byte_vector der = key.sign_der(digest.view());
    ASSERT_GT(der.size(), 2u);
    ASSERT_LT(der[1], 0x80u);
    byte_vector extended = der;
    extended[1] = byte_t(extended[1] + 3);
    extended.push_back(0x02);
    extended.push_back(0x01);
    extended.push_back(0x01);
    EXPECT_FALSE(public_value->verify(signature_algorithm::ecdsa_secp256r1_sha256, digest.view(), extended.view()));
}

TEST(EcdsaTest, SecretScalarLeadingZeroShapes) {
    const byte_vector digest = digest_of("secret scalar shape independence");
    for (const ec_curve curve: {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1}) {
        const size_t bytes = field_bytes(curve);
        const bigint scalars[] = {bigint(1), bigint(2), bigint(3), bigint(0x0F0F0F0FULL),
                                  bigint(1).shl(200).add(bigint(7))};
        for (const bigint& scalar: scalars) {
            const byte_vector raw = scalar.to_bytes();
            byte_vector key(bytes, 0);
            for (size_t i = 0; i < raw.size(); ++i) {
                key[bytes - raw.size() + i] = raw[i];
            }
            der_writer writer;
            writer.begin_sequence();
            writer.write_integer(bigint(1));
            writer.write_octet_string(const_byte_view(key.data(), key.size()));
            writer.end_sequence();
            const optional<ec_private_key> parsed = ec_private_key::parse(writer.finish().view(), curve);
            ASSERT_TRUE(parsed.has_value()) << curve_name(curve).data();
            const ec_public_key public_key = parsed->public_key();
            EXPECT_TRUE(public_key.is_valid()) << curve_name(curve).data();
            const ecdsa_signature signature = parsed->sign(digest.view());
            EXPECT_TRUE(public_key.verify(digest.view(), signature)) << curve_name(curve).data();
            const ec_private_key peer = ec_private_key::generate(curve);
            const byte_vector shared = parsed->exchange(peer.public_key());
            EXPECT_EQ(shared.size(), bytes);
            EXPECT_EQ(shared, peer.exchange(public_key));
        }
    }
}

TEST(EcdsaTest, DigestShapes) {
    for (const ec_curve curve: {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1}) {
        const ec_private_key key = ec_private_key::generate(curve);
        const ec_public_key public_key = key.public_key();
        const byte_vector digests[] = {byte_vector(32, 0x00), byte_vector(32, 0xFF), byte_vector(32, 0x00),
                                       digest_of("digest shape")};
        for (size_t index = 0; index < 4; ++index) {
            byte_vector digest = digests[index];
            digest[digest.size() - 1] = static_cast<byte_t>(digest[digest.size() - 1] | 0x01U);
            const ecdsa_signature signature = key.sign(digest.view());
            EXPECT_TRUE(public_key.verify(digest.view(), signature)) << curve_name(curve).data();
        }
    }
}

TEST(EcdsaTest, DefaultPublicKeyAndMalformedPointsAreRejected) {
    const ec_public_key empty;
    EXPECT_FALSE(empty.is_valid());
    EXPECT_EQ(empty.curve(), ec_curve::secp256r1);
    EXPECT_TRUE(empty.encode().empty());
    const ecdsa_signature signature{bigint(1), bigint(1)};
    EXPECT_FALSE(empty.verify(const_byte_view(), signature));

    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    const byte_vector valid = key.public_key().encode();
    byte_vector wrong_prefix = valid;
    wrong_prefix[0] = 0x05;
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, wrong_prefix.view()).has_value());
    EXPECT_FALSE(
            ec_public_key::parse(ec_curve::secp256r1, const_byte_view(valid.data(), valid.size() - 1)).has_value());
    byte_vector all_ff(valid.size(), 0xFF);
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, all_ff.view()).has_value());
    byte_vector zeros(valid.size(), 0);
    zeros[0] = 0x04;
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, zeros.view()).has_value());

    byte_vector compressed(33, 0xFF);
    compressed[0] = 0x02;
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, compressed.view()).has_value());
    const byte_vector wrong_curve_point = key.public_key().encode();
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp384r1, wrong_curve_point.view()).has_value());
    const byte_vector truncated_point(10, 0);
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, truncated_point.view()).has_value());
}

TEST(EcdsaTest, ParsesAndRejectsPrivateKeyShapes) {
    EXPECT_FALSE(ec_private_key::parse(const_byte_view()).has_value());
    EXPECT_FALSE(ec_private_key::parse(const_byte_view(), ec_curve::secp256r1).has_value());
    const byte_vector garbage = {0x01, 0x02, 0x03};
    EXPECT_FALSE(ec_private_key::parse(garbage.view()).has_value());
    EXPECT_FALSE(ec_private_key::parse(garbage.view(), ec_curve::secp256r1).has_value());

    const byte_vector zero_scalar(32, 0x00);
    const byte_vector max_scalar(32, 0xFF);
    auto sec1 = [](const int version, const byte_vector& scalar) {
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(bigint(version));
        writer.write_octet_string(const_byte_view(scalar.data(), scalar.size()));
        writer.end_sequence();
        return writer.finish();
    };
    const byte_vector zero_der = sec1(1, zero_scalar);
    const byte_vector max_der = sec1(1, max_scalar);
    const byte_vector bad_version = sec1(2, zero_scalar);
    const byte_vector good_scalar(32, 0);
    byte_vector one_scalar(32, 0);
    one_scalar[31] = 1;
    const byte_vector one_der = sec1(1, one_scalar);
    EXPECT_FALSE(ec_private_key::parse(zero_der.view(), ec_curve::secp256r1).has_value());
    EXPECT_FALSE(ec_private_key::parse(max_der.view(), ec_curve::secp256r1).has_value());
    EXPECT_FALSE(ec_private_key::parse(bad_version.view(), ec_curve::secp256r1).has_value());
    EXPECT_FALSE(ec_private_key::parse(one_der.view()).has_value());
    const optional<ec_private_key> parsed = ec_private_key::parse(one_der.view(), ec_curve::secp256r1);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(parsed->is_valid());
    EXPECT_EQ(parsed->curve(), ec_curve::secp256r1);

    ec_private_key copied(*parsed);
    ec_private_key assigned;
    assigned = copied;
    ec_private_key moved(move(copied));
    ec_private_key move_assigned;
    move_assigned = move(moved);
    EXPECT_TRUE(assigned.is_valid());
    EXPECT_TRUE(move_assigned.is_valid());
    EXPECT_EQ(move_assigned.public_key().encode(), parsed->public_key().encode());
    (void) good_scalar;
}

TEST(EcdsaTest, RejectsTrailingPrivateKeyData) {
    byte_vector scalar(32, 0);
    scalar[31] = 1;
    der_writer sec1_writer;
    sec1_writer.begin_sequence();
    sec1_writer.write_integer(bigint(1));
    sec1_writer.write_octet_string(const_byte_view(scalar.data(), scalar.size()));
    sec1_writer.end_sequence();
    const byte_vector sec1 = sec1_writer.finish();
    ASSERT_TRUE(ec_private_key::parse(sec1.view(), ec_curve::secp256r1).has_value());

    der_writer trailing_inner_writer;
    trailing_inner_writer.begin_sequence();
    trailing_inner_writer.write_integer(bigint(1));
    trailing_inner_writer.write_octet_string(const_byte_view(scalar.data(), scalar.size()));
    trailing_inner_writer.write_integer(bigint(0));
    trailing_inner_writer.end_sequence();
    const byte_vector trailing_inner = trailing_inner_writer.finish();
    EXPECT_FALSE(ec_private_key::parse(trailing_inner.view(), ec_curve::secp256r1).has_value());

    byte_vector trailing_top_level = sec1;
    trailing_top_level.push_back(0x05);
    trailing_top_level.push_back(0x00);
    EXPECT_FALSE(ec_private_key::parse(trailing_top_level.view(), ec_curve::secp256r1).has_value());
    EXPECT_FALSE(ec_private_key::parse(trailing_top_level.view()).has_value());

    const byte_vector ec_public_key_oid = from_hex("2a8648ce3d0201").value();
    const byte_vector p256_oid = from_hex("2a8648ce3d030107").value();
    auto make_pkcs8 = [&](const byte_vector& inner, const bool trailing_element) {
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(bigint(0));
        writer.begin_sequence();
        writer.write_oid(const_byte_view(ec_public_key_oid.data(), ec_public_key_oid.size()));
        writer.write_oid(const_byte_view(p256_oid.data(), p256_oid.size()));
        writer.end_sequence();
        writer.write_octet_string(const_byte_view(inner.data(), inner.size()));
        if (trailing_element) {
            writer.write_integer(bigint(0));
        }
        writer.end_sequence();
        return writer.finish();
    };
    const byte_vector pkcs8 = make_pkcs8(sec1, false);
    ASSERT_TRUE(ec_private_key::parse(pkcs8.view()).has_value());
    const byte_vector pkcs8_trailing_inner = make_pkcs8(sec1, true);
    EXPECT_FALSE(ec_private_key::parse(pkcs8_trailing_inner.view()).has_value());
    const byte_vector pkcs8_trailing_sec1 = make_pkcs8(trailing_inner, false);
    EXPECT_FALSE(ec_private_key::parse(pkcs8_trailing_sec1.view()).has_value());
    byte_vector pkcs8_top_level = pkcs8;
    pkcs8_top_level.push_back(0x05);
    pkcs8_top_level.push_back(0x00);
    EXPECT_FALSE(ec_private_key::parse(pkcs8_top_level.view()).has_value());
    EXPECT_FALSE(ec_private_key::parse(pkcs8_top_level.view(), ec_curve::secp256r1).has_value());
}

TEST(EcdsaTest, RejectsCurveMismatchAndOversizedDigests) {
    const ec_private_key p256 = ec_private_key::generate(ec_curve::secp256r1);
    const ec_private_key p384 = ec_private_key::generate(ec_curve::secp384r1);
    EXPECT_THROW(static_cast<void>(p256.exchange(p384.public_key())), value_exception);
    EXPECT_THROW(static_cast<void>(p384.exchange(p256.public_key())), value_exception);

    const ec_private_key p521 = ec_private_key::generate(ec_curve::secp521r1);
    const byte_vector long_digest(80, 0xA5);
    for (const ec_curve curve: {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1}) {
        const ec_private_key key = ec_private_key::generate(curve);
        const ecdsa_signature signature = key.sign(long_digest.view());
        EXPECT_TRUE(key.public_key().verify(long_digest.view(), signature));
    }
    const ecdsa_signature signature = p521.sign(const_byte_view());
    EXPECT_TRUE(p521.public_key().verify(const_byte_view(), signature));
}

TEST(EcdsaTest, ParsesSec1ParametersAndPublicKeyForms) {
    const ec_curve curves[] = {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1};
    for (const ec_curve curve: curves) {
        const size_t size = field_bytes(curve);
        const byte_vector params = ecc_parameters(ecc_curve_oid_for(curve));
        const byte_vector params_der = ecc_sec1_valid(size, params);
        const optional<ec_private_key> with_params = ec_private_key::parse(params_der.view());
        ASSERT_TRUE(with_params.has_value()) << curve_name(curve).data();
        EXPECT_EQ(with_params->curve(), curve);
        EXPECT_TRUE(with_params->is_valid());
        const optional<ec_private_key> known = ec_private_key::parse(params_der.view(), curve);
        ASSERT_TRUE(known.has_value()) << curve_name(curve).data();
        EXPECT_EQ(known->curve(), curve);
        EXPECT_EQ(known->public_key().encode().size(), 1 + 2 * size);

        const byte_vector implicit_public = ecc_tlv(0x81, byte_vector{0x00, 0xAA, 0xBB});
        const byte_vector constructed_public = ecc_tlv(0xA1, ecc_tlv(0x03, byte_vector{0x00, 0xAA, 0xBB}));
        const byte_vector fallback_public = ecc_tlv(0xA1, byte_vector{0x00});
        const byte_vector public_forms[] = {implicit_public, constructed_public, fallback_public};
        for (const byte_vector& public_form: public_forms) {
            const byte_vector der = ecc_sec1_valid(size, params, public_form);
            EXPECT_TRUE(ec_private_key::parse(der.view()).has_value()) << curve_name(curve).data();
            EXPECT_TRUE(ec_private_key::parse(der.view(), curve).has_value()) << curve_name(curve).data();
            const byte_vector reversed = ecc_sec1_valid(size, public_form, params);
            EXPECT_FALSE(ec_private_key::parse(reversed.view()).has_value()) << curve_name(curve).data();
            EXPECT_FALSE(ec_private_key::parse(reversed.view(), curve).has_value()) << curve_name(curve).data();
        }
        const byte_vector public_only = ecc_sec1_valid(size, byte_vector(), constructed_public);
        EXPECT_FALSE(ec_private_key::parse(public_only.view()).has_value());
        EXPECT_TRUE(ec_private_key::parse(public_only.view(), curve).has_value());
    }
}

TEST(EcdsaTest, RejectsMalformedSec1Shapes) {
    const byte_vector key32 = ecc_tlv(0x04, ecc_scalar(32));
    const byte_vector params = ecc_parameters(ecc_oid_p256());
    auto rejected = [](const byte_vector& der) {
        EXPECT_FALSE(ec_private_key::parse(der.view()).has_value());
        EXPECT_FALSE(ec_private_key::parse(der.view(), ec_curve::secp256r1).has_value());
    };
    rejected(ecc_tlv(0x04, byte_vector{0x00}));
    rejected(byte_vector{0x30});
    rejected(ecc_tlv(0x30, byte_vector()));
    rejected(ecc_sec1(ecc_integer(1), byte_vector()));
    rejected(ecc_sec1(ecc_tlv(0x04, byte_vector{0x01}), key32));
    rejected(ecc_sec1(ecc_tlv(0x02, byte_vector{0x00, 0x01}), key32));
    rejected(ecc_sec1(ecc_integer(0), key32));
    rejected(ecc_sec1(ecc_integer(2), key32));
    rejected(ecc_sec1(ecc_integer(1), ecc_tlv(0x02, byte_vector{0x01})));
    rejected(ecc_sec1(ecc_integer(1), byte_vector{0x04, 0x20, 0x01}));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0x05, byte_vector())));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0x82, byte_vector{0x00})));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0x80, byte_vector{0x00})));
    rejected(ecc_sec1(ecc_integer(1), key32, params, params));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0x81, byte_vector{0x00}), params));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA1, ecc_tlv(0x03, byte_vector{0x00})),
                      ecc_tlv(0xA1, ecc_tlv(0x03, byte_vector{0x00}))));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA0, byte_vector())));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA0, ecc_tlv(0x04, byte_vector{0x01}))));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA0, [&] {
                          byte_vector content = ecc_oid(ecc_oid_p256());
                          ecc_append(content, ecc_tlv(0x05, byte_vector()));
                          return content;
                      }())));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA0, ecc_tlv(0x06, byte_vector()))));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_parameters(ecc_oid_unknown())));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0x81, byte_vector())));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0x81, byte_vector{0x08})));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA1, byte_vector())));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA1, byte_vector{0x08})));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA1, ecc_tlv(0x04, byte_vector{0x00}))));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA1, ecc_tlv(0x03, byte_vector()))));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA1, ecc_tlv(0x03, byte_vector{0x08}))));
    rejected(ecc_sec1(ecc_integer(1), key32, ecc_tlv(0xA1, [&] {
                          byte_vector content = ecc_tlv(0x03, byte_vector{0x00, 0xAA});
                          ecc_append(content, ecc_tlv(0x05, byte_vector()));
                          return content;
                      }())));
    EXPECT_FALSE(ec_private_key::parse(ecc_sec1_valid(32, byte_vector(), byte_vector()).view()).has_value());
    const byte_vector trailing = [&] {
        byte_vector der = ecc_sec1_valid(32, params);
        der.push_back(0x05);
        der.push_back(0x00);
        return der;
    }();
    rejected(trailing);

    const byte_vector p256_with_params = ecc_sec1_valid(32, params);
    EXPECT_FALSE(ec_private_key::parse(p256_with_params.view(), ec_curve::secp384r1).has_value());
    const byte_vector p384_with_params = ecc_sec1_valid(48, ecc_parameters(ecc_oid_p384()));
    EXPECT_FALSE(ec_private_key::parse(p384_with_params.view(), ec_curve::secp256r1).has_value());
    EXPECT_TRUE(ec_private_key::parse(p384_with_params.view()).has_value());
    const byte_vector p521_with_params = ecc_sec1_valid(66, ecc_parameters(ecc_oid_p521()));
    EXPECT_TRUE(ec_private_key::parse(p521_with_params.view()).has_value());
}

TEST(EcdsaTest, ParsesAndRejectsPkcs8Shapes) {
    const ec_curve curves[] = {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1};
    for (const ec_curve curve: curves) {
        const byte_vector der = ecc_pkcs8_valid(field_bytes(curve), ecc_curve_oid_for(curve));
        const optional<ec_private_key> parsed = ec_private_key::parse(der.view());
        ASSERT_TRUE(parsed.has_value()) << curve_name(curve).data();
        EXPECT_EQ(parsed->curve(), curve);
        EXPECT_TRUE(parsed->is_valid());
    }

    const byte_vector key_octets = ecc_tlv(0x04, ecc_sec1_valid(32));
    const byte_vector valid_algorithm = ecc_algorithm(ecc_oid_ec_public(), ecc_oid_p256());
    auto rejected = [](const byte_vector& der) { EXPECT_FALSE(ec_private_key::parse(der.view()).has_value()); };
    rejected(ecc_pkcs8(ecc_tlv(0x04, byte_vector{0x00}), valid_algorithm, key_octets));
    rejected(ecc_pkcs8(ecc_integer(0), ecc_tlv(0x04, byte_vector{0x00}), key_octets));
    rejected(ecc_pkcs8(ecc_integer(0), ecc_tlv(0x30, byte_vector()), key_octets));
    rejected(ecc_pkcs8(ecc_integer(0),
                       ecc_tlv(0x30,
                               [&] {
                                   byte_vector content = ecc_oid(ecc_oid_ec_public());
                                   return content;
                               }()),
                       key_octets));
    rejected(ecc_pkcs8(ecc_integer(0), ecc_algorithm(ecc_oid_rsa(), ecc_oid_p256()), key_octets));
    rejected(ecc_pkcs8(ecc_integer(0),
                       ecc_tlv(0x30,
                               [&] {
                                   byte_vector content = ecc_oid(ecc_oid_ec_public());
                                   ecc_append(content, ecc_integer(1));
                                   return content;
                               }()),
                       key_octets));
    rejected(ecc_pkcs8(ecc_integer(0),
                       ecc_tlv(0x30,
                               [&] {
                                   byte_vector content = ecc_oid(ecc_oid_ec_public());
                                   ecc_append(content, ecc_tlv(0x06, byte_vector()));
                                   return content;
                               }()),
                       key_octets));
    rejected(ecc_pkcs8(ecc_integer(0), ecc_algorithm(ecc_oid_ec_public(), ecc_oid_unknown()), key_octets));
    rejected(ecc_pkcs8(ecc_integer(0), ecc_algorithm(ecc_oid_ec_public(), ecc_oid_p256(), ecc_integer(1)), key_octets));
    rejected(ecc_pkcs8(ecc_integer(0), valid_algorithm, byte_vector()));
    rejected(ecc_pkcs8(ecc_integer(0), valid_algorithm, ecc_tlv(0x02, byte_vector{0x01})));
    rejected(ecc_pkcs8(ecc_integer(0), valid_algorithm, key_octets, ecc_integer(1)));
    const byte_vector trailing_der = [&] {
        byte_vector der = ecc_pkcs8_valid(32, ecc_oid_p256());
        der.push_back(0x05);
        der.push_back(0x00);
        return der;
    }();
    rejected(trailing_der);
    rejected(ecc_pkcs8(ecc_integer(0), valid_algorithm, ecc_tlv(0x04, ecc_tlv(0x30, byte_vector()))));
    rejected(ecc_pkcs8(ecc_integer(0), valid_algorithm,
                       ecc_tlv(0x04, ecc_sec1_valid(32, ecc_parameters(ecc_oid_p384())))));
    rejected(ecc_tlv(0x30, ecc_integer(1)));
    rejected(ecc_tlv(0x30, byte_vector()));
    rejected(ecc_tlv(0x30, [&] {
        byte_vector content = ecc_integer(1);
        ecc_append(content, ecc_tlv(0x04, ecc_scalar(32)));
        return content;
    }()));
    rejected(byte_vector{0x30});
}

TEST(EcdsaTest, PublicKeyPointEdgeCases) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    const byte_vector valid = key.public_key().encode();
    const size_t size = field_bytes(ec_curve::secp256r1);
    byte_vector bad_x = valid;
    for (size_t i = 1; i <= size; ++i) {
        bad_x[i] = 0xFF;
    }
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, bad_x.view()).has_value());
    byte_vector bad_y = valid;
    for (size_t i = 1 + size; i < valid.size(); ++i) {
        bad_y[i] = 0xFF;
    }
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, bad_y.view()).has_value());

    size_t accepted_even = 0;
    size_t accepted_odd = 0;
    size_t rejected_nonresidue = 0;
    for (size_t candidate = 0; candidate < 40; ++candidate) {
        byte_vector compressed(1 + size, 0);
        compressed[0] = 0x02;
        compressed[size] = static_cast<byte_t>(candidate);
        const optional<ec_public_key> even = ec_public_key::parse(ec_curve::secp256r1, compressed.view());
        compressed[0] = 0x03;
        const optional<ec_public_key> odd = ec_public_key::parse(ec_curve::secp256r1, compressed.view());
        if (even.has_value() && odd.has_value()) {
            ++accepted_even;
            ++accepted_odd;
            const byte_vector even_encoded = even->encode();
            const byte_vector odd_encoded = odd->encode();
            EXPECT_EQ(even_encoded[1], odd_encoded[1]);
            EXPECT_NE(to_hex(even_encoded), to_hex(odd_encoded));
            const byte_t parity = even_encoded.back() & 0x01;
            EXPECT_EQ(parity, byte_t(0));
            EXPECT_EQ(odd_encoded.back() & 0x01, byte_t(1));
        } else {
            EXPECT_FALSE(even.has_value() && odd.has_value());
            ++rejected_nonresidue;
        }
    }
    EXPECT_GT(accepted_even, 0u);
    EXPECT_GT(accepted_odd, 0u);
    EXPECT_GT(rejected_nonresidue, 0u);
    byte_vector wrong_size(1 + size - 1, 0);
    wrong_size[0] = 0x02;
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, wrong_size.view()).has_value());
    byte_vector invalid_tag(1 + size, 0);
    invalid_tag[0] = 0x05;
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, invalid_tag.view()).has_value());

    for (const ec_curve curve: {ec_curve::secp521r1}) {
        const ec_private_key peer = ec_private_key::generate(curve);
        const byte_vector uncompressed = peer.public_key().encode();
        byte_vector compressed;
        compressed.push_back(static_cast<byte_t>(0x02 | (uncompressed.back() & 1)));
        ecc_append(compressed, byte_vector(uncompressed.begin() + 1, uncompressed.begin() + 1 + field_bytes(curve)));
        const optional<ec_public_key> parsed = ec_public_key::parse(curve, compressed.view());
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(to_hex(parsed->encode()), to_hex(uncompressed));
    }
}

TEST(EcdsaTest, RejectsFieldCoordinateEqualToPrime) {
    byte_vector point;
    point.push_back(0x04);
    ecc_append(point, ecc_hex("ffffffff00000001000000000000000000000000ffffffffffffffffffffffff"));
    ecc_append(point, ecc_hex("66485c780e2f83d72433bd5d84a06bb6541c2af31dae871728bf856a174f93f4"));
    ASSERT_EQ(point.size(), 65u);
    EXPECT_FALSE(ec_public_key::parse(ec_curve::secp256r1, point.view()).has_value());
}

TEST(EcdsaTest, AcceptsSec1PublicKeyUnusedBitsSeven) {
    const byte_vector params = ecc_parameters(ecc_oid_p256());
    const byte_vector implicit_public = ecc_tlv(0x81, byte_vector{0x07, 0xAA, 0xBB});
    const byte_vector constructed_public = ecc_tlv(0xA1, ecc_tlv(0x03, byte_vector{0x07, 0xAA, 0xBB}));
    const byte_vector fallback_public = ecc_tlv(0xA1, byte_vector{0x07});
    const byte_vector forms[] = {implicit_public, constructed_public, fallback_public};
    for (const byte_vector& form: forms) {
        const byte_vector der = ecc_sec1_valid(32, params, form);
        EXPECT_TRUE(ec_private_key::parse(der.view()).has_value());
        EXPECT_TRUE(ec_private_key::parse(der.view(), ec_curve::secp256r1).has_value());
    }
}

TEST(EcdsaTest, RejectsPrivateScalarEqualToOrder) {
    const byte_vector order = ecc_hex("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551");
    const byte_vector der = ecc_sec1(ecc_integer(1), ecc_tlv(0x04, order));
    EXPECT_FALSE(ec_private_key::parse(der.view()).has_value());
    EXPECT_FALSE(ec_private_key::parse(der.view(), ec_curve::secp256r1).has_value());
}

TEST(EcdsaTest, ExchangeRejectsInvalidKeysAndCurves) {
    const ec_private_key valid = ec_private_key::generate(ec_curve::secp256r1);
    const ec_public_key valid_public = valid.public_key();
    const ec_private_key unused = ec_private_key::generate(ec_curve::secp256r1);
    const ec_public_key default_public;
    EXPECT_THROW(static_cast<void>(unused.exchange(default_public)), value_exception);
    const ec_private_key default_private;
    EXPECT_THROW(static_cast<void>(default_private.exchange(valid_public)), value_exception);
    EXPECT_THROW(static_cast<void>(default_private.exchange(default_public)), value_exception);
    const ec_private_key other_curve = ec_private_key::generate(ec_curve::secp521r1);
    EXPECT_THROW(static_cast<void>(valid.exchange(other_curve.public_key())), value_exception);
}

TEST(EcdsaTest, MovedFromPrivateKeysFailValidity) {
    ec_private_key source = ec_private_key::generate(ec_curve::secp256r1);
    const ec_private_key moved(move(source));
    EXPECT_TRUE(moved.is_valid());
    EXPECT_FALSE(source.is_valid());
    EXPECT_THROW(static_cast<void>(source.public_key()), value_exception);
    EXPECT_THROW(static_cast<void>(source.sign(const_byte_view())), value_exception);

    ec_private_key assigned_source = ec_private_key::generate(ec_curve::secp256r1);
    ec_private_key target;
    target = move(assigned_source);
    EXPECT_TRUE(target.is_valid());
    EXPECT_FALSE(assigned_source.is_valid());
    EXPECT_THROW(static_cast<void>(assigned_source.public_key()), value_exception);
    EXPECT_THROW(static_cast<void>(assigned_source.sign(const_byte_view())), value_exception);
}

TEST(EcdsaTest, CoversRfc6979RejectionVector) {
    const byte_vector scalar = ecc_hex("c9afa9d845ba75166b5c215767b1d6934e50c3db36e89b127b8a622b120f6721");
    const byte_vector der = ecc_sec1(ecc_integer(1), ecc_tlv(0x04, scalar));
    const optional<ec_private_key> key = ec_private_key::parse(der.view(), ec_curve::secp256r1);
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of("wv[vnX");
    const ecdsa_signature signature = key->sign(digest.view());
    EXPECT_EQ(to_hex(signature.r.to_bytes()), "efd9073b652e76da1b5a019c0e4a2e3fa529b035a6abb91ef67f0ed7a1f21234");
    EXPECT_EQ(to_hex(signature.s.to_bytes()), "3db4706c9d9f4a4fe13bb5e08ef0fab53a57dbab2061c83a35fa411c68d2ba33");
    EXPECT_TRUE(key->public_key().verify(digest.view(), signature));
}

TEST(EcdsaTest, MatchesRfc6979StandardVectors) {
    const ec_curve curves[] = {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1};
    const char* digests[] = {
            "af2bdbe1aa9b6ec1e2ade1d694f41fc71a831d0268e9891562113d8a62add1bf",
            "9a9083505bc92276aec4be312696ef7bf3bf603f4bbd381196a029f340585312313bca4a9b5b890efee42c77b1ee25fe",
            "39a5e04aaff7455d9850c605364f514c11324ce64016960d23d5dc57d3ffd8f49a739468ab8049bf18eef820cdb1ad6c"
            "9015f838556bc7fad4138b23fdf986c7"};
    const char* expected_r[] = {
            "efd48b2aacb6a8fd1140dd9cd45e81d69d2c877b56aaf991c34d0ea84eaf3716",
            "ce71c021e3eaa2b85a7f39fd7eedd1ad860eb086d0fb29ff75a6471eb1f7f7ea0cd916eabb4c0cfaf0be31abc50c6fab",
            "9cfb10dd68e6139f368a6a6382bf595a69c1ad0802b91b0c5ca0bdaf72cc71ceb9c6f3ed4306f03b777dd9a8948075ea12"
            "3393136912d0b5a103f231ca9ab73c8a"};
    const char* expected_s[] = {
            "f7cb1c942d657c41d436c7a1b6e29f65f3e900dbb9aff4064dc4ab2f843acda8",
            "afc132846f10172392ff3d3fd4e3565979ee8fb18c6aa980fb4885dc4cd607f22cdad65e4f112ceffa4a42f7bec50490",
            "0b21adc8d9f000c3ce728d5f381f7bfdf1ffa10f518f3711faaec123953dd98f2ad48c3fc4aed84ac4255e808010daab6ea"
            "66a1d0f980f0360968f1c2c51e05170"};
    const byte_vector raw_key = ecc_hex("c9afa9d845ba75166b5c215767b1d6934e50c3db36e89b127b8a622b120f6721");
    for (size_t index = 0; index < 3; ++index) {
        const size_t size = field_bytes(curves[index]);
        byte_vector scalar(size, 0);
        for (size_t i = 0; i < raw_key.size(); ++i) {
            scalar[size - raw_key.size() + i] = raw_key[i];
        }
        const byte_vector der = ecc_sec1(ecc_integer(1), ecc_tlv(0x04, scalar));
        const optional<ec_private_key> key = ec_private_key::parse(der.view(), curves[index]);
        ASSERT_TRUE(key.has_value()) << curve_name(curves[index]).data();
        const byte_vector digest = ecc_hex(digests[index]);
        const ecdsa_signature signature = key->sign(digest.view());
        EXPECT_EQ(to_hex(signature.r.to_bytes()), expected_r[index]) << curve_name(curves[index]).data();
        EXPECT_EQ(to_hex(signature.s.to_bytes()), expected_s[index]) << curve_name(curves[index]).data();
        EXPECT_TRUE(key->public_key().verify(digest.view(), signature)) << curve_name(curves[index]).data();
    }
}

TEST(EcdsaTest, GeneratesValidPrivateKeysAcrossCurves) {
    for (const ec_curve curve: {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1}) {
        for (size_t index = 0; index < 4; ++index) {
            const ec_private_key key = ec_private_key::generate(curve);
            ASSERT_TRUE(key.is_valid()) << curve_name(curve).data();
            const ec_public_key public_key = key.public_key();
            ASSERT_TRUE(public_key.is_valid()) << curve_name(curve).data();
            const byte_vector digest = digest_of("key generation coverage");
            const ecdsa_signature signature = key.sign(digest.view());
            EXPECT_TRUE(public_key.verify(digest.view(), signature)) << curve_name(curve).data();
        }
    }
}

TEST(EcdsaTest, RejectsPkcs8AlgorithmWithoutOid) {
    const byte_vector key_octets = ecc_tlv(0x04, ecc_sec1_valid(32));
    const byte_vector algorithm = ecc_tlv(0x30, ecc_integer(1));
    EXPECT_FALSE(ec_private_key::parse(ecc_pkcs8(ecc_integer(0), algorithm, key_octets).view()).has_value());
}
