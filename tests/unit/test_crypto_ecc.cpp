#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/string/string_view.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    const char* curve_name(ec_curve curve) {
        switch (curve) {
            case ec_curve::secp384r1:
                return "secp384r1";
            case ec_curve::secp521r1:
                return "secp521r1";
            default:
                return "secp256r1";
        }
    }
    size_t field_bytes(ec_curve curve) {
        switch (curve) {
            case ec_curve::secp384r1:
                return 48;
            case ec_curve::secp521r1:
                return 66;
            default:
                return 32;
        }
    }
    byte_vector digest_of(const char* text) {
        const string_view view(text);
        return SHA256::hash(const_byte_view(reinterpret_cast<const byte_t*>(view.data()), view.size()));
    }
} // namespace


TEST(EcdsaTest, SignVerifyAcrossCurves) {
    for (ec_curve curve: {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1}) {
        const ec_private_key key = ec_private_key::generate(curve);
        ASSERT_TRUE(key.is_valid()) << curve_name(curve);
        const ec_public_key public_key = key.public_key();
        ASSERT_TRUE(public_key.is_valid()) << curve_name(curve);
        EXPECT_EQ(public_key.encode().size(), 1 + 2 * field_bytes(curve));
        const byte_vector digest = digest_of("NeForce ECDSA coverage message");
        const ecdsa_signature signature = key.sign(digest.view());
        EXPECT_TRUE(public_key.verify(digest.view(), signature)) << curve_name(curve);
        byte_vector tampered(digest.begin(), digest.end());
        tampered[0] = byte_t(tampered[0] ^ 0x01);
        EXPECT_FALSE(public_key.verify(tampered.view(), signature)) << curve_name(curve);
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
        EXPECT_EQ(to_hex(first), to_hex(second)) << curve_name(curve);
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
        ASSERT_TRUE(parsed.has_value()) << curve_name(curve);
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
