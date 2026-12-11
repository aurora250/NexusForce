#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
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

    byte_vector digest_of(const string_view text) {
        return SHA256::hash(const_byte_view(reinterpret_cast<const byte_t*>(text.data()), text.size()));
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
