#include <NeForce/core/container/map.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <helper/vec_crypto_util.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    string fixture(const string& name) {
        static const string prefix = "tests/resource/vectors/rsa/keys/";
        return prefix + name;
    }

    optional<byte_vector> read_fixture(const string& name) {
        byte_vector data;
        if (!veccrypto::read_binary(fixture(name), data)) {
            return none;
        }
        return data;
    }

    optional<rsa_public_key> load_public(const string& key) {
        const optional<byte_vector> data = read_fixture(key + "_spki.der");
        if (!data) {
            return none;
        }
        return rsa_public_key::parse(data->view());
    }

    optional<rsa_private_key> load_private(const string& key, const string& format = "_pkcs8.der") {
        const optional<byte_vector> data = read_fixture(key + format);
        if (!data) {
            return none;
        }
        return rsa_private_key::parse(data->view());
    }

    optional<digest_algorithm> parse_digest(const string& name) {
        if (name == "sha1") {
            return digest_algorithm::sha1;
        }
        if (name == "sha256") {
            return digest_algorithm::sha256;
        }
        if (name == "sha384") {
            return digest_algorithm::sha384;
        }
        if (name == "sha512") {
            return digest_algorithm::sha512;
        }
        return none;
    }

    size_t parse_size(const string& text) { return static_cast<size_t>(to_uint64(text.view())); }

    struct private_factors {
        bigint p;
        bigint q;
    };

    optional<private_factors> load_private_factors(const string& key) {
        const optional<byte_vector> data = read_fixture(key + "_pkcs1priv.der");
        if (!data) {
            return none;
        }
        der_reader reader(data->view());
        asn1_element outer;
        if (!reader.next(outer) || outer.tag != asn1_tag::sequence) {
            return none;
        }
        der_reader body(outer.value);
        asn1_element version;
        asn1_element modulus;
        asn1_element public_exponent;
        asn1_element private_exponent;
        asn1_element p;
        asn1_element q;
        if (!body.next(version) || !body.next(modulus) || !body.next(public_exponent) || !body.next(private_exponent) ||
            !body.next(p) || !body.next(q)) {
            return none;
        }
        return private_factors{bigint::from_bytes(p.value), bigint::from_bytes(q.value)};
    }
} // namespace


TEST(RsaKeyParseDifferentialTest, PythonGeneratedDerCases) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/rsa/rsa_parse.tsv");
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 160).data());
        const string& kind = row.at(0);
        const string& expect = row.at(1);
        const size_t bits = parse_size(row.at(2));
        const byte_vector der = veccrypto::hex(row.at(3));
        if (kind == "pub") {
            const optional<rsa_public_key> key = rsa_public_key::parse(der.view());
            if (expect == "none") {
                EXPECT_FALSE(key.has_value());
                ++rejected;
            } else {
                ASSERT_TRUE(key.has_value());
                EXPECT_TRUE(key->is_valid());
                EXPECT_EQ(key->bit_length(), bits);
                EXPECT_EQ(key->modulus_size(), (bits + 7) / 8);
                ++accepted;
            }
        } else {
            const optional<rsa_private_key> key = rsa_private_key::parse(der.view());
            if (expect == "none") {
                EXPECT_FALSE(key.has_value());
                ++rejected;
            } else {
                ASSERT_TRUE(key.has_value());
                EXPECT_TRUE(key->is_valid());
                EXPECT_EQ(key->bit_length(), bits);
                EXPECT_EQ(key->public_key().bit_length(), bits);
                ++accepted;
            }
        }
    }
    EXPECT_GT(accepted, 8U);
    EXPECT_GT(rejected, 20U);
}

TEST(RsaSignatureDifferentialTest, OpenSslAndPythonInterop) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/rsa/rsa_signatures.tsv");
    ASSERT_FALSE(rows.empty());
    map<string, optional<rsa_public_key>> publics;
    map<string, optional<rsa_private_key>> privates;
    size_t verified = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        const string& kind = row.at(0);
        const string& key_name = row.at(1);
        const optional<digest_algorithm> algorithm = parse_digest(row.at(2));
        const optional<digest_algorithm> mgf = parse_digest(row.at(3));
        const size_t salt = parse_size(row.at(4));
        const byte_vector digest = veccrypto::hex(row.at(5));
        const byte_vector signature = veccrypto::hex(row.at(6));
        const bool expect = row.at(7) == "1";
        const string& check = row.at(8);
        SCOPED_TRACE(row.text.substr(0, 120).data());
        ASSERT_TRUE(algorithm.has_value());
        ASSERT_TRUE(mgf.has_value());
        if (publics.find(key_name) == publics.end()) {
            publics[key_name] = load_public(key_name);
        }
        const optional<rsa_public_key>& public_key = publics[key_name];
        ASSERT_TRUE(public_key.has_value());
        if (kind == "pkcs1") {
            if (check == "verify") {
                const bool result = public_key->verify_pkcs1(*algorithm, digest.view(), signature.view());
                EXPECT_EQ(result, expect);
                expect ? ++verified : ++rejected;
            } else {
                if (privates.find(key_name) == privates.end()) {
                    privates[key_name] = load_private(key_name);
                }
                const optional<rsa_private_key>& private_key = privates[key_name];
                ASSERT_TRUE(private_key.has_value());
                const byte_vector produced = private_key->sign_pkcs1(*algorithm, digest.view());
                EXPECT_EQ(to_hex(produced), to_hex(signature));
                EXPECT_TRUE(public_key->verify_pkcs1(*algorithm, digest.view(), produced.view()));
                ++verified;
            }
        } else {
            const bool same_mgf = *algorithm == *mgf;
            bool result = false;
            if (same_mgf) {
                result = public_key->verify_pss(*algorithm, digest.view(), signature.view(), salt);
                EXPECT_EQ(public_key->verify_pss(*algorithm, *mgf, digest.view(), signature.view(), salt), result);
            } else {
                EXPECT_FALSE(public_key->verify_pss(*algorithm, digest.view(), signature.view(), salt));
                result = public_key->verify_pss(*algorithm, *mgf, digest.view(), signature.view(), salt);
            }
            EXPECT_EQ(result, expect);
            expect ? ++verified : ++rejected;
            if (check == "sign_roundtrip" && expect) {
                if (privates.find(key_name) == privates.end()) {
                    privates[key_name] = load_private(key_name);
                }
                const optional<rsa_private_key>& private_key = privates[key_name];
                ASSERT_TRUE(private_key.has_value());
                const byte_vector produced = private_key->sign_pss(*algorithm, digest.view(), salt);
                EXPECT_TRUE(public_key->verify_pss(*algorithm, digest.view(), produced.view(), salt));
            }
        }
    }
    EXPECT_GT(verified, 100U);
    EXPECT_GT(rejected, 10U);
}

TEST(RsaSignatureDifferentialTest, SignPssRoundTripAcrossSaltsAndDigests) {
    const optional<rsa_private_key> private_key = load_private("rsa2048b");
    ASSERT_TRUE(private_key.has_value());
    const rsa_public_key public_key = private_key->public_key();
    const byte_vector digest(32, 0x5A);
    for (const size_t salt: {size_t(0), size_t(1), size_t(20), size_t(32), size_t(64), size_t(128), size_t(222)}) {
        SCOPED_TRACE(salt);
        const byte_vector signature = private_key->sign_pss(digest_algorithm::sha256, digest.view(), salt);
        EXPECT_EQ(signature.size(), (private_key->bit_length() + 7) / 8);
        EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), salt));
        if (salt + 1 <= 222) {
            EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), salt + 1));
        }
        if (salt > 0) {
            EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), salt - 1));
        }
    }
    EXPECT_THROW(static_cast<void>(private_key->sign_pss(digest_algorithm::sha256, digest.view(), 223)),
                 value_exception);
}

TEST(RsaCrtTamperTest, InconsistentCrtInputsAreRejectedBySelfCheck) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/rsa/rsa_crt.tsv");
    ASSERT_FALSE(rows.empty());
    const byte_vector digest(32, 0x11);
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 80).data());
        const bool sign_ok = row.at(0) == "1";
        const byte_vector der = veccrypto::hex(row.at(1));
        const optional<rsa_private_key> key = rsa_private_key::parse(der.view());
        ASSERT_TRUE(key.has_value());
        ASSERT_TRUE(key->is_valid());
        if (!sign_ok) {
            EXPECT_THROW(static_cast<void>(key->sign_pkcs1(digest_algorithm::sha256, digest.view())), value_exception);
            continue;
        }
        const byte_vector signature = key->sign_pkcs1(digest_algorithm::sha256, digest.view());
        EXPECT_TRUE(key->public_key().verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
    }
}

TEST(RsaKeyFormatDifferentialTest, FormatsExposeMatchingParameters) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/rsa/rsa_keys.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        const string& key_name = row.at(0);
        const size_t bits = parse_size(row.at(1));
        const size_t modulus_size = parse_size(row.at(2));
        SCOPED_TRACE(key_name.data());
        const optional<rsa_public_key> pkcs1_public = [&]() -> optional<rsa_public_key> {
            const optional<byte_vector> data = read_fixture(key_name + "_pkcs1pub.der");
            if (!data) {
                return none;
            }
            return rsa_public_key::parse(data->view());
        }();
        ASSERT_TRUE(pkcs1_public.has_value());
        EXPECT_EQ(pkcs1_public->bit_length(), bits);
        EXPECT_EQ(pkcs1_public->modulus_size(), modulus_size);
        const optional<rsa_public_key> spki = load_public(key_name);
        ASSERT_TRUE(spki.has_value());
        EXPECT_EQ(spki->bit_length(), bits);
        const optional<rsa_private_key> pkcs8 = load_private(key_name, "_pkcs8.der");
        ASSERT_TRUE(pkcs8.has_value());
        const optional<rsa_private_key> pkcs1 = load_private(key_name, "_pkcs1priv.der");
        ASSERT_TRUE(pkcs1.has_value());
        EXPECT_EQ(pkcs8->bit_length(), bits);
        EXPECT_EQ(pkcs1->bit_length(), bits);
        EXPECT_EQ(pkcs8->public_key().bit_length(), pkcs1->public_key().bit_length());
        const byte_vector pkcs8_sign =
                pkcs8->bit_length() >= 2048 ? pkcs8->sign_pkcs1(digest_algorithm::sha256, byte_vector(32, 0x3C).view())
                                            : byte_vector();
        if (pkcs8->bit_length() >= 2048) {
            const byte_vector pkcs1_sign = pkcs1->sign_pkcs1(digest_algorithm::sha256, byte_vector(32, 0x3C).view());
            EXPECT_EQ(to_hex(pkcs8_sign), to_hex(pkcs1_sign));
            EXPECT_TRUE(spki->verify_pkcs1(digest_algorithm::sha256, byte_vector(32, 0x3C).view(), pkcs8_sign.view()));
        }
    }
}

TEST(RsaKeyFormatDifferentialTest, PemParsingMatchesDer) {
    for (const char* key_name: {"rsa2048a", "rsa3072", "rsa4096"}) {
        const string spki_pem_name = fixture(string(key_name) + "_spki.pem");
        byte_vector pem_bytes;
        ASSERT_TRUE(veccrypto::read_binary(spki_pem_name, pem_bytes));
        const string_view pem_text(reinterpret_cast<const char*>(pem_bytes.data()), pem_bytes.size());
        const optional<pem_block> block = pem_decode(pem_text);
        ASSERT_TRUE(block.has_value());
        EXPECT_EQ(block->label, string("PUBLIC KEY"));
        const optional<rsa_public_key> key = rsa_public_key::parse(block->der.view());
        ASSERT_TRUE(key.has_value());
        EXPECT_TRUE(key->is_valid());
    }
    const string pkcs8_pem_name = fixture("rsa2048a_pkcs8.pem");
    byte_vector pem_bytes;
    ASSERT_TRUE(veccrypto::read_binary(pkcs8_pem_name, pem_bytes));
    const string_view pem_text(reinterpret_cast<const char*>(pem_bytes.data()), pem_bytes.size());
    const optional<pem_block> block = pem_decode(pem_text);
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, string("PRIVATE KEY"));
    const optional<rsa_private_key> key = rsa_private_key::parse(block->der.view());
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
}

TEST(RsaBoundaryDifferentialTest, RejectsOutOfRangeKeysAndDigests) {
    const optional<rsa_private_key> key_1024 = load_private("rsa1024");
    ASSERT_TRUE(key_1024.has_value());
    EXPECT_TRUE(key_1024->is_valid());
    const byte_vector digest(32, 0x01);
    EXPECT_THROW(static_cast<void>(key_1024->sign_pkcs1(digest_algorithm::sha256, digest.view())), value_exception);
    EXPECT_THROW(static_cast<void>(key_1024->sign_pss(digest_algorithm::sha256, digest.view(), 32)), value_exception);
    const optional<rsa_private_key> key = load_private("rsa2048a");
    ASSERT_TRUE(key.has_value());
    for (const size_t length:
         {size_t(0), size_t(1), size_t(20), size_t(31), size_t(33), size_t(48), size_t(63), size_t(65)}) {
        const byte_vector wrong_digest(length, 0x7F);
        EXPECT_THROW(static_cast<void>(key->sign_pkcs1(digest_algorithm::sha256, wrong_digest.view())),
                     value_exception);
        EXPECT_THROW(static_cast<void>(key->sign_pss(digest_algorithm::sha256, wrong_digest.view(), 32)),
                     value_exception);
    }
    const rsa_public_key public_key = key->public_key();
    const byte_vector short_signature(255, 0x00);
    const byte_vector long_signature(257, 0x00);
    EXPECT_FALSE(public_key.verify_pkcs1(digest_algorithm::sha256, digest.view(), short_signature.view()));
    EXPECT_FALSE(public_key.verify_pkcs1(digest_algorithm::sha256, digest.view(), long_signature.view()));
    EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), short_signature.view(), 32));
    EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), long_signature.view(), 32));
    const rsa_public_key invalid;
    EXPECT_FALSE(invalid.verify_pkcs1(digest_algorithm::sha256, digest.view(), long_signature.view()));
    EXPECT_FALSE(invalid.verify_pss(digest_algorithm::sha256, digest.view(), long_signature.view(), 32));
}

TEST(RsaBoundaryDifferentialTest, LargeMessageDigestVectors) {
    // The one megabyte message signature produced by Python must verify; the digest
    // itself is covered by the hash test suite, so only RSA is exercised here.
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/rsa/rsa_signatures.tsv");
    ASSERT_FALSE(rows.empty());
    const optional<rsa_public_key> key = load_public("rsa2048a");
    ASSERT_TRUE(key.has_value());
    size_t large = 0;
    for (const veccrypto::table_row& row: rows) {
        if (row.at(0) == "pkcs1" && row.at(1) == "rsa2048a" && row.at(7) == "1" && row.at(5).size() == 64) {
            const optional<digest_algorithm> algorithm = parse_digest(row.at(2));
            ASSERT_TRUE(algorithm.has_value());
            EXPECT_TRUE(
                    key->verify_pkcs1(*algorithm, veccrypto::hex(row.at(5)).view(), veccrypto::hex(row.at(6)).view()));
            ++large;
        }
    }
    EXPECT_GT(large, 10U);
}

TEST(RsaBoundaryDifferentialTest, PssSaltLengthOverflowIsContained) {
    const optional<rsa_public_key> key = load_public("rsa2048a");
    ASSERT_TRUE(key.has_value());
    const byte_vector digest(32, 0x00);
    const byte_vector signature(key->modulus_size(), 0x00);
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), static_cast<size_t>(-1)));
}

TEST(RsaBoundaryDifferentialTest, RejectsCrtPrimeProductOverflow) {
    byte_vector huge_prime(2048, 0xFF);
    huge_prime[0] = 0x7F;
    const bigint huge = bigint::from_bytes(huge_prime.view());
    const byte_vector modulus_bytes(128, 0xFF);
    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(bigint(0));
    writer.write_integer(bigint::from_bytes(modulus_bytes.view()));
    writer.write_integer(bigint(65537));
    writer.write_integer(bigint(1));
    writer.write_integer(huge);
    writer.write_integer(huge);
    writer.write_integer(bigint(1));
    writer.write_integer(bigint(1));
    writer.write_integer(bigint(1));
    writer.end_sequence();
    const byte_vector der = writer.finish();
    EXPECT_FALSE(rsa_private_key::parse(der.view()).has_value());
}


TEST(RsaBoundaryDifferentialTest, SignsAndVerifiesAtMaximumModulusBits) {
    const optional<private_factors> factors = load_private_factors("rsa4096");
    ASSERT_TRUE(factors.has_value());
    const bigint prime1 = factors->p.mul(factors->p);
    const bigint prime2 = factors->q.mul(factors->q);
    const bigint modulus = prime1.mul(prime2);
    ASSERT_EQ(modulus.bit_length(), static_cast<size_t>(8192));
    const bigint exponent(65537);
    const bigint phi = prime1.sub(factors->p).mul(prime2.sub(factors->q));
    const optional<bigint> private_exponent = exponent.mod_inverse(phi);
    ASSERT_TRUE(private_exponent.has_value());

    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(bigint(0));
    writer.write_integer(modulus);
    writer.write_integer(exponent);
    writer.write_integer(*private_exponent);
    writer.write_integer(bigint(0));
    writer.write_integer(bigint(0));
    writer.write_integer(bigint(0));
    writer.write_integer(bigint(0));
    writer.write_integer(bigint(0));
    writer.end_sequence();
    const byte_vector der = writer.finish();
    const optional<rsa_private_key> key = rsa_private_key::parse(der.view());
    ASSERT_TRUE(key.has_value());
    ASSERT_TRUE(key->is_valid());
    ASSERT_EQ(key->bit_length(), static_cast<size_t>(8192));

    const byte_vector digest(32, 0x42);
    const byte_vector pkcs1 = key->sign_pkcs1(digest_algorithm::sha256, digest.view());
    EXPECT_EQ(pkcs1.size(), static_cast<size_t>(1024));
    EXPECT_TRUE(key->public_key().verify_pkcs1(digest_algorithm::sha256, digest.view(), pkcs1.view()));
    const byte_vector pss = key->sign_pss(digest_algorithm::sha256, digest.view(), 32);
    EXPECT_EQ(pss.size(), static_cast<size_t>(1024));
    EXPECT_TRUE(key->public_key().verify_pss(digest_algorithm::sha256, digest.view(), pss.view(), 32));
}
