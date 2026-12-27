#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <helper/vec_crypto_util.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    optional<ec_curve> parse_curve(const string& name) {
        if (name == "secp256r1") {
            return ec_curve::secp256r1;
        }
        if (name == "secp384r1") {
            return ec_curve::secp384r1;
        }
        if (name == "secp521r1") {
            return ec_curve::secp521r1;
        }
        return none;
    }

    bigint scalar(const string& text) {
        const byte_vector bytes = veccrypto::hex(text);
        return bigint::from_bytes(bytes.view());
    }

    size_t field_bytes(const ec_curve curve) {
        switch (curve) {
            case ec_curve::secp384r1:
                return 48;
            case ec_curve::secp521r1:
                return 66;
            default:
                return 32;
        }
    }

    string canonical(bigint value, const size_t bytes) { return to_hex(value.to_bytes(bytes)); }
} // namespace


TEST(EccKeyDifferentialTest, ParsesGeneratedKeyEncodings) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/ecc/ecc_keys.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(1).data());
        const optional<ec_curve> curve = parse_curve(row.at(0));
        ASSERT_TRUE(curve.has_value());
        const optional<ec_private_key> sec1 = ec_private_key::parse(veccrypto::hex(row.at(2)).view());
        ASSERT_TRUE(sec1.has_value());
        EXPECT_TRUE(sec1->is_valid());
        EXPECT_EQ(sec1->curve(), *curve);
        const optional<private_key> pkcs8 = private_key::parse(veccrypto::hex(row.at(4)).view());
        ASSERT_TRUE(pkcs8.has_value());
        EXPECT_EQ(pkcs8->type(), public_key::algorithm::ec);
        const optional<ec_public_key> pkcs8_public = pkcs8->corresponding_public_key().as_ec();
        ASSERT_TRUE(pkcs8_public.has_value());
        EXPECT_EQ(to_hex(pkcs8_public->encode()), row.at(6));
        EXPECT_EQ(to_hex(sec1->public_key().encode()), row.at(6));
        const optional<ec_private_key> no_params = ec_private_key::parse(veccrypto::hex(row.at(3)).view(), *curve);
        ASSERT_TRUE(no_params.has_value());
        EXPECT_EQ(to_hex(no_params->public_key().encode()), row.at(6));
        EXPECT_FALSE(ec_private_key::parse(veccrypto::hex(row.at(3)).view()).has_value());
        const byte_vector spki = veccrypto::hex(row.at(5));
        const optional<public_key> unified = public_key::parse(spki.view());
        ASSERT_TRUE(unified.has_value());
        EXPECT_EQ(unified->type(), public_key::algorithm::ec);
        const optional<ec_public_key> parsed = unified->as_ec();
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(to_hex(parsed->encode()), row.at(6));
        const optional<ec_public_key> compressed = ec_public_key::parse(*curve, veccrypto::hex(row.at(7)).view());
        ASSERT_TRUE(compressed.has_value());
        EXPECT_EQ(to_hex(compressed->encode()), row.at(6));
    }
}

TEST(EccSignatureDifferentialTest, VerifiesPythonRandomNonceSignatures) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/ecc/ecc_ecdsa.tsv");
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 96).data());
        const optional<ec_curve> curve = parse_curve(row.at(0));
        ASSERT_TRUE(curve.has_value());
        const optional<ec_private_key> key = ec_private_key::parse(veccrypto::hex(row.at(1)).view());
        ASSERT_TRUE(key.has_value());
        const ec_public_key public_key = key->public_key();
        ecdsa_signature signature;
        signature.r = scalar(row.at(3));
        signature.s = scalar(row.at(4));
        const byte_vector digest = veccrypto::hex(row.at(2));
        const bool expect = row.at(5) == "1";
        EXPECT_EQ(public_key.verify(digest.view(), signature), expect);
        if (expect) {
            ++accepted;
            ecdsa_signature tampered = signature;
            tampered.s = signature.s.add(bigint(1));
            EXPECT_FALSE(public_key.verify(digest.view(), tampered));
            ecdsa_signature zero_r = signature;
            zero_r.r = bigint(0);
            ecdsa_signature zero_s = signature;
            zero_s.s = bigint(0);
            EXPECT_FALSE(public_key.verify(digest.view(), zero_r));
            EXPECT_FALSE(public_key.verify(digest.view(), zero_s));
        } else {
            ++rejected;
        }
    }
    EXPECT_GT(accepted, 20U);
    EXPECT_GT(rejected, 10U);
}

TEST(EccSignatureDifferentialTest, MatchesRfc6979DeterministicNonce) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/ecc/ecc_rfc6979.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 96).data());
        const optional<ec_private_key> key = ec_private_key::parse(veccrypto::hex(row.at(1)).view());
        ASSERT_TRUE(key.has_value());
        const byte_vector digest = veccrypto::hex(row.at(2));
        const ecdsa_signature signature = key->sign(digest.view());
        EXPECT_EQ(canonical(signature.r, field_bytes(key->curve())),
                  canonical(scalar(row.at(3)), field_bytes(key->curve())));
        EXPECT_EQ(canonical(signature.s, field_bytes(key->curve())),
                  canonical(scalar(row.at(4)), field_bytes(key->curve())));
        EXPECT_TRUE(key->public_key().verify(digest.view(), signature));
        const ecdsa_signature repeated = key->sign(digest.view());
        EXPECT_EQ(repeated.r.compare(signature.r), 0);
        EXPECT_EQ(repeated.s.compare(signature.s), 0);
        const byte_vector der = key->sign_der(digest.view());
        der_reader reader(der.view());
        asn1_element sequence_element;
        ASSERT_TRUE(reader.next(sequence_element));
        EXPECT_EQ(sequence_element.tag, asn1_tag::sequence);
        ASSERT_TRUE(reader.enter(sequence_element));
        asn1_element r_element;
        asn1_element s_element;
        ASSERT_TRUE(reader.next(r_element));
        ASSERT_TRUE(reader.next(s_element));
        EXPECT_TRUE(reader.empty());
        EXPECT_EQ(r_element.tag, asn1_tag::integer);
        EXPECT_EQ(s_element.tag, asn1_tag::integer);
        EXPECT_EQ(bigint::from_bytes(r_element.value).compare(signature.r), 0);
        EXPECT_EQ(bigint::from_bytes(s_element.value).compare(signature.s), 0);
    }
}

TEST(EccEcdhDifferentialTest, MatchesIndependentPythonSharedSecret) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/ecc/ecc_ecdh.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 96).data());
        const optional<ec_curve> curve = parse_curve(row.at(0));
        ASSERT_TRUE(curve.has_value());
        const optional<ec_private_key> key = ec_private_key::parse(veccrypto::hex(row.at(1)).view());
        ASSERT_TRUE(key.has_value());
        const optional<ec_public_key> peer = ec_public_key::parse(*curve, veccrypto::hex(row.at(2)).view());
        ASSERT_TRUE(peer.has_value());
        const byte_vector shared = key->exchange(*peer);
        EXPECT_EQ(to_hex(shared), row.at(3));
        EXPECT_EQ(shared.size(), field_bytes(*curve));
    }
}

TEST(EccPointDifferentialTest, RejectsMalformedAndInvalidPoints) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/ecc/ecc_points.tsv");
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 96).data());
        const optional<ec_curve> curve = parse_curve(row.at(0));
        ASSERT_TRUE(curve.has_value());
        const byte_vector point = veccrypto::hex(row.at(1));
        const optional<ec_public_key> parsed = ec_public_key::parse(*curve, point.view());
        if (row.at(2) == "1") {
            ASSERT_TRUE(parsed.has_value());
            EXPECT_TRUE(parsed->is_valid());
            EXPECT_EQ(to_hex(parsed->encode()), row.at(3));
            ++accepted;
        } else {
            EXPECT_FALSE(parsed.has_value());
            ++rejected;
        }
    }
    EXPECT_GT(accepted, 4U);
    EXPECT_GT(rejected, 20U);
}

TEST(EccKeyDifferentialTest, DocumentedPkcs8PathForEcPrivateKey) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/ecc/ecc_keys.tsv");
    ASSERT_FALSE(rows.empty());
    EXPECT_TRUE(ec_private_key::parse(veccrypto::hex(rows[0].at(4)).view()).has_value());
}

TEST(EccKeyDifferentialTest, RejectsUnknownSec1Version) {
    byte_vector der = veccrypto::hex("302502010104200bf7add145323ea0861cb147b3e09d36515c83333a04b486fa63376f81227b50");
    der[4] = 0x07;
    EXPECT_FALSE(ec_private_key::parse(der.view()).has_value());
}

TEST(EccPointDifferentialTest, VerifiesWrongCurvePointRejected) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/ecc/ecc_keys.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        const optional<ec_curve> curve = parse_curve(row.at(0));
        ASSERT_TRUE(curve.has_value());
        const byte_vector point = veccrypto::hex(row.at(6));
        for (const ec_curve other: {ec_curve::secp256r1, ec_curve::secp384r1, ec_curve::secp521r1}) {
            if (other == *curve) {
                continue;
            }
            EXPECT_FALSE(ec_public_key::parse(other, point.view()).has_value()) << row.at(1).data();
        }
    }
}

TEST(EccBoundaryDifferentialTest, CrossCurveExchangeAndInvalidKeysThrow) {
    const ec_private_key p256 = ec_private_key::generate(ec_curve::secp256r1);
    ASSERT_TRUE(p256.is_valid());
    const optional<ec_public_key> p384 = ec_public_key::parse(
            ec_curve::secp384r1, ec_private_key::generate(ec_curve::secp384r1).public_key().encode().view());
    ASSERT_TRUE(p384.has_value());
    EXPECT_THROW(static_cast<void>(p256.exchange(*p384)), value_exception);
    const ec_private_key invalid_private;
    EXPECT_FALSE(invalid_private.is_valid());
    EXPECT_THROW(static_cast<void>(invalid_private.sign(byte_vector(32, 1).view())), value_exception);
    EXPECT_THROW(static_cast<void>(invalid_private.public_key()), value_exception);
    EXPECT_THROW(static_cast<void>(invalid_private.exchange(p256.public_key())), value_exception);
    const ec_public_key invalid_public;
    EXPECT_FALSE(invalid_public.is_valid());
    EXPECT_TRUE(invalid_public.encode().empty());
    EXPECT_FALSE(invalid_public.verify(byte_vector(32, 1).view(), ecdsa_signature{bigint(1), bigint(1)}));
}

TEST(EccBoundaryDifferentialTest, SignatureRangeAndDigestLengthBoundaries) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    const ec_public_key public_key = key.public_key();
    const byte_vector digest(32, 0x2A);
    const ecdsa_signature signature = key.sign(digest.view());
    EXPECT_TRUE(public_key.verify(digest.view(), signature));
    for (const size_t length: {size_t(0), size_t(1), size_t(31), size_t(33), size_t(64), size_t(100)}) {
        const byte_vector other(length, 0x2B);
        if (length != digest.size()) {
            EXPECT_FALSE(public_key.verify(other.view(), signature));
        }
    }
    // r and s must be in [1, n-1]. Overflowing values are rejected rather than reduced.
    const byte_vector wide(33, 0xFF);
    const bigint huge = bigint::from_bytes(wide.view());
    ecdsa_signature invalid = signature;
    invalid.r = huge;
    EXPECT_FALSE(public_key.verify(digest.view(), invalid));
    invalid = signature;
    invalid.s = huge;
    EXPECT_FALSE(public_key.verify(digest.view(), invalid));
    invalid = signature;
    invalid.r = bigint(0);
    EXPECT_FALSE(public_key.verify(digest.view(), invalid));
    invalid.s = bigint(0);
    EXPECT_FALSE(public_key.verify(digest.view(), invalid));
}

TEST(EccBoundaryDifferentialTest, EmptyDigestIsSignedDeterministically) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    const ecdsa_signature first = key.sign(const_byte_view());
    const ecdsa_signature second = key.sign(const_byte_view());
    EXPECT_EQ(first.r.compare(second.r), 0);
    EXPECT_EQ(first.s.compare(second.s), 0);
    EXPECT_TRUE(key.public_key().verify(const_byte_view(), first));
}

TEST(EccBoundaryDifferentialTest, RejectsPkcs8AlgorithmWithoutOid) {
    const byte_vector scalar = bigint(1).to_bytes(32);
    der_writer sec1;
    sec1.begin_sequence();
    sec1.write_integer(bigint(1));
    sec1.write_octet_string(scalar.view());
    sec1.end_sequence();
    const byte_vector inner = sec1.finish();
    der_writer pkcs8;
    pkcs8.begin_sequence();
    pkcs8.write_integer(bigint(0));
    pkcs8.begin_sequence();
    pkcs8.write_integer(bigint(1));
    pkcs8.end_sequence();
    pkcs8.write_octet_string(inner.view());
    pkcs8.end_sequence();
    const byte_vector der = pkcs8.finish();
    EXPECT_FALSE(ec_private_key::parse(der.view()).has_value());
}
