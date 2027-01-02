#include <NeForce/core/algorithm/compare.hpp>
#include <NeForce/core/algorithm/shift.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/ed448.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/encrypt/aes256.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/hash/shake256.hpp>
#include <NeForce/core/kdf/hkdf.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <helper/vector_fixture.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    vector<vector<string>> load_rows(const string& name) {
        static const string root = test::fixture_root() + "/thirdparty/acvp/";
        const string text = test::read_text(root + name);
        vector<vector<string>> rows;
        for (const string& line: text.split_line(false)) {
            if (line.empty() || line[0] == '#') {
                continue;
            }
            rows.push_back(line.split('|', false));
        }
        return rows;
    }

    byte_vector bytes(const string& text) { return text.empty() ? byte_vector{} : test::hex_bytes(text); }

    digest_algorithm digest_of(const string& name) {
        if (name == "SHA-1" || name == "SHA1") {
            return digest_algorithm::sha1;
        }
        if (name == "SHA2-256" || name == "SHA-256") {
            return digest_algorithm::sha256;
        }
        if (name == "SHA2-384" || name == "SHA-384") {
            return digest_algorithm::sha384;
        }
        if (name == "SHA2-512" || name == "SHA-512") {
            return digest_algorithm::sha512;
        }
        ADD_FAILURE() << "unsupported digest " << name.data();
        return digest_algorithm::sha256;
    }

    byte_vector digest_of(const digest_algorithm algorithm, const byte_vector& message) {
        switch (algorithm) {
            case digest_algorithm::sha1:
                return SHA1::hash(message.view());
            case digest_algorithm::sha256:
                return SHA256::hash(message.view());
            case digest_algorithm::sha384:
                return SHA384::hash(message.view());
            case digest_algorithm::sha512:
                return SHA512::hash(message.view());
            default:
                return {};
        }
    }

    void expect_bytes(const byte_vector& actual, const byte_vector& expected, const string& what) {
        ASSERT_EQ(actual.size(), expected.size()) << what.data();
        EXPECT_EQ(actual, expected) << what.data();
    }

    void expect_prefix(const byte_vector& actual, const byte_vector& expected, const string& what) {
        ASSERT_GE(actual.size(), expected.size()) << what.data();
        EXPECT_TRUE(equal(actual.begin(), actual.begin() + static_cast<ptrdiff_t>(expected.size()), expected.begin()))
                << what.data();
    }

    ec_curve curve_of(const string& name, const size_t field_bytes, bool& ok) {
        ok = true;
        if (name == "P-256" && field_bytes == 32) {
            return ec_curve::secp256r1;
        }
        if (name == "P-384" && field_bytes == 48) {
            return ec_curve::secp384r1;
        }
        if (name == "P-521" && field_bytes == 66) {
            return ec_curve::secp521r1;
        }
        ok = false;
        return ec_curve::secp256r1;
    }

    byte_vector fixed_bytes(const string& hex, const size_t length) {
        const byte_vector decoded = bytes(hex);
        if (decoded.size() > length) {
            return {};
        }
        byte_vector result(length, 0);
        copy(decoded.begin(), decoded.end(), result.begin() + static_cast<ptrdiff_t>(length - decoded.size()));
        return result;
    }

    template <size_t N>
    array<byte_t, N> fixed_array(const string& hex, bool& ok) {
        const byte_vector decoded = bytes(hex);
        array<byte_t, N> result{};
        ok = decoded.size() == N;
        if (ok) {
            copy(decoded.begin(), decoded.end(), result.begin());
        }
        return result;
    }


    optional<ec_private_key> private_key_from_scalar(const ec_curve curve, const string& scalar_hex) {
        const byte_vector scalar = bytes(scalar_hex);
        if (scalar.empty()) {
            return none;
        }
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(bigint(1));
        writer.write_octet_string(scalar.view());
        writer.end_sequence();
        return ec_private_key::parse(writer.finish().view(), curve);
    }

    optional<ec_public_key> public_key_from_coordinates(const ec_curve curve, const size_t field_bytes,
                                                        const string& x_hex, const string& y_hex) {
        const byte_vector x = fixed_bytes(x_hex, field_bytes);
        const byte_vector y = fixed_bytes(y_hex, field_bytes);
        if (x.empty() || y.empty()) {
            return none;
        }
        byte_vector point;
        point.push_back(0x04);
        point.insert(point.end(), x.begin(), x.end());
        point.insert(point.end(), y.begin(), y.end());
        return ec_public_key::parse(curve, point.view());
    }

    const vector<string>& require_row(const vector<string>& row, const size_t count, const string& id) {
        if (row.size() < count) {
            ADD_FAILURE() << "acvp row " << id.data() << " has " << row.size() << " columns, expected " << count;
        }
        return row;
    }
} // namespace


TEST(AcvpAes, Ecb) {
    const vector<vector<string>> rows = load_rows("aes_ecb.tsv");
    ASSERT_EQ(rows.size(), 1418U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 6, raw.empty() ? string() : raw[0]);
        if (row.size() < 6) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const size_t key_bits = static_cast<size_t>(to_uint64(row[1].view()));
        const byte_vector key = bytes(row[3]);
        const byte_vector input = bytes(row[4]);
        const byte_vector expected = bytes(row[5]);
        const byte_vector actual = row[2] == "encrypt"
                                           ? (key_bits == 128 ? AES128::encrypt_ecb(input.view(), key.view())
                                                              : AES256::encrypt_ecb(input.view(), key.view()))
                                           : (key_bits == 128 ? AES128::decrypt_ecb(input.view(), key.view())
                                                              : AES256::decrypt_ecb(input.view(), key.view()));
        expect_bytes(actual, expected, "aes-ecb");
    }
}

TEST(AcvpAes, Cbc) {
    const vector<vector<string>> rows = load_rows("aes_cbc.tsv");
    ASSERT_EQ(rows.size(), 834U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 7, raw.empty() ? string() : raw[0]);
        if (row.size() < 7) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const byte_vector key = bytes(row[3]);
        const byte_vector iv = bytes(row[4]);
        const byte_vector input = bytes(row[5]);
        const byte_vector expected = bytes(row[6]);
        const byte_vector actual = row[2] == "encrypt" ? AES256::encrypt_cbc(input.view(), key.view(), iv.view())
                                                       : AES256::decrypt_cbc(input.view(), key.view(), iv.view());
        expect_bytes(actual, expected, "aes-cbc");
    }
}

TEST(AcvpAes, Gcm) {
    const vector<vector<string>> rows = load_rows("aes_gcm.tsv");
    ASSERT_EQ(rows.size(), 60U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 12, raw.empty() ? string() : raw[0]);
        if (row.size() < 12) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const size_t key_bits = static_cast<size_t>(to_uint64(row[1].view()));
        const size_t tag_bytes = static_cast<size_t>(to_uint64(row[3].view())) / 8;
        const byte_vector key = bytes(row[5]);
        const byte_vector iv = bytes(row[6]);
        const byte_vector aad = bytes(row[7]);
        const byte_vector input = bytes(row[8]);
        const byte_vector expected = bytes(row[9]);
        const byte_vector expected_tag = bytes(row[10]);
        const aes_key_size size = key_bits == 128   ? aes_key_size::bits_128
                                  : key_bits == 192 ? aes_key_size::bits_192
                                                    : aes_key_size::bits_256;
        const aes_gcm cipher(size, key.view());
        ASSERT_TRUE(cipher.is_valid());
        const bool expect_pass = row[11] == "1";
        if (row[4] == "encrypt") {
            byte_vector tag(tag_bytes);
            const byte_vector actual = cipher.encrypt(input.view(), iv.view(), aad.view(), tag.data(), tag_bytes);
            expect_bytes(actual, expected, "aes-gcm ciphertext");
            expect_bytes(tag, expected_tag, "aes-gcm tag");
        } else if (expect_pass) {
            const byte_vector actual = cipher.decrypt(input.view(), iv.view(), aad.view(), expected_tag.view());
            expect_bytes(actual, expected, "aes-gcm plaintext");
        } else {
            bool threw = false;
            try {
                (void) cipher.decrypt(input.view(), iv.view(), aad.view(), expected_tag.view());
            } catch (const exception&) {
                threw = true;
            }
            EXPECT_TRUE(threw);
        }
    }
}

TEST(AcvpHash, Sha2) {
    for (const pair<const char*, digest_algorithm>& item:
         vector<pair<const char*, digest_algorithm>>{{"sha2_256.tsv", digest_algorithm::sha256},
                                                     {"sha2_384.tsv", digest_algorithm::sha384},
                                                     {"sha2_512.tsv", digest_algorithm::sha512}}) {
        const vector<vector<string>> rows = load_rows(item.first);
        ASSERT_GT(rows.size(), 100U);
        for (const vector<string>& raw: rows) {
            const vector<string>& row = require_row(raw, 4, raw.empty() ? string() : raw[0]);
            if (row.size() < 4) {
                continue;
            }
            SCOPED_TRACE(row[0].data());
            const byte_vector message = bytes(row[2]);
            const byte_vector expected = bytes(row[3]);
            expect_bytes(digest_of(item.second, message), expected, "sha2");
        }
    }
}

TEST(AcvpHash, Shake256) {
    const vector<vector<string>> rows = load_rows("shake256.tsv");
    ASSERT_GT(rows.size(), 200U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 5, raw.empty() ? string() : raw[0]);
        if (row.size() < 5) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const byte_vector message = bytes(row[3]);
        const byte_vector expected = bytes(row[4]);
        const size_t out_len = static_cast<size_t>(to_uint64(row[2].view())) / 8;
        expect_bytes(SHAKE256::hash(message.view(), out_len), expected, "shake256");
    }
}

TEST(AcvpHmac, Sha1AndSha2) {
    for (const pair<const char*, hmac_algorithm>& item:
         vector<pair<const char*, hmac_algorithm>>{{"hmac_sha1.tsv", hmac_algorithm::sha1},
                                                   {"hmac_sha256.tsv", hmac_algorithm::sha256},
                                                   {"hmac_sha384.tsv", hmac_algorithm::sha384},
                                                   {"hmac_sha512.tsv", hmac_algorithm::sha512}}) {
        const vector<vector<string>> rows = load_rows(item.first);
        ASSERT_GT(rows.size(), 900U);
        for (const vector<string>& raw: rows) {
            const vector<string>& row = require_row(raw, 7, raw.empty() ? string() : raw[0]);
            if (row.size() < 7) {
                continue;
            }
            SCOPED_TRACE(row[0].data());
            const byte_vector key = bytes(row[4]);
            const byte_vector message = bytes(row[5]);
            const byte_vector expected = bytes(row[6]);
            const byte_vector actual = HMAC::hash(item.second, key.view(), message.view());
            expect_prefix(actual, expected, "hmac");
        }
    }
}

TEST(AcvpHkdf, Sp800_56C) {
    const vector<vector<string>> rows = load_rows("hkdf.tsv");
    ASSERT_GT(rows.size(), 140U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 6, raw.empty() ? string() : raw[0]);
        if (row.size() < 6) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const byte_vector ikm = bytes(row[2]);
        const byte_vector salt = bytes(row[3]);
        const byte_vector info = bytes(row[4]);
        const byte_vector expected = bytes(row[5]);
        byte_vector actual;
        if (row[1] == "SHA2-256") {
            actual = HKDF::derive(ikm.view(), salt.view(), info.view(), expected.size());
        } else if (row[1] == "SHA2-384") {
            actual = HKDF_SHA384::derive(ikm.view(), salt.view(), info.view(), expected.size());
        } else {
            actual = HKDF_SHA512::derive(ikm.view(), salt.view(), info.view(), expected.size());
        }
        expect_bytes(actual, expected, "hkdf");
    }
}

TEST(AcvpEcdsa, SigVer) {
    const vector<vector<string>> rows = load_rows("ecdsa_sigver.tsv");
    ASSERT_GT(rows.size(), 40U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 9, raw.empty() ? string() : raw[0]);
        if (row.size() < 9) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        bool curve_ok = false;
        const size_t field_bytes = row[1] == "P-256" ? 32 : row[1] == "P-384" ? 48 : 66;
        const ec_curve curve = curve_of(row[1], field_bytes, curve_ok);
        const digest_algorithm algorithm = digest_of(row[2]);
        const byte_vector message = bytes(row[3]);
        const byte_vector digest = digest_of(algorithm, message);
        byte_vector point;
        point.push_back(0x04);
        const byte_vector x = fixed_bytes(row[4], field_bytes);
        const byte_vector y = fixed_bytes(row[5], field_bytes);
        if (curve_ok && !x.empty() && !y.empty()) {
            point.insert(point.end(), x.begin(), x.end());
            point.insert(point.end(), y.begin(), y.end());
        }
        const bool expected = row[8] == "1";
        bool actual = false;
        const optional<ec_public_key> key =
                curve_ok && point.size() == 1 + 2 * field_bytes ? ec_public_key::parse(curve, point.view()) : none;
        if (key) {
            ecdsa_signature signature{bigint::from_bytes(bytes(row[6]).view()),
                                      bigint::from_bytes(bytes(row[7]).view())};
            actual = key->verify(digest.view(), signature);
        }
        EXPECT_EQ(actual, expected);
    }
}


TEST(AcvpEcdsa, SigGenAdaptedToDeterministicNonce) {
    const vector<vector<string>> rows = load_rows("ecdsa_siggen.tsv");
    ASSERT_EQ(rows.size(), 90U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 9, raw.empty() ? string() : raw[0]);
        if (row.size() < 9) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        bool curve_ok = false;
        const size_t field_bytes = row[1] == "P-256" ? 32 : row[1] == "P-384" ? 48 : 66;
        const ec_curve curve = curve_of(row[1], field_bytes, curve_ok);
        const digest_algorithm algorithm = digest_of(row[2]);
        const byte_vector digest = digest_of(algorithm, bytes(row[6]));
        const optional<ec_private_key> private_key = curve_ok ? private_key_from_scalar(curve, row[3]) : none;
        const optional<ec_public_key> public_key =
                curve_ok ? public_key_from_coordinates(curve, field_bytes, row[4], row[5]) : none;
        ASSERT_TRUE(private_key.has_value()) << row[0].data();
        ASSERT_TRUE(public_key.has_value()) << row[0].data();
        const ecdsa_signature generated = private_key->sign(digest.view());
        EXPECT_TRUE(public_key->verify(digest.view(), generated));
        const ecdsa_signature official{bigint::from_bytes(bytes(row[7]).view()),
                                       bigint::from_bytes(bytes(row[8]).view())};
        EXPECT_TRUE(public_key->verify(digest.view(), official));
    }
}

TEST(AcvpRsa, SigVer) {
    const vector<vector<string>> rows = load_rows("rsa_sigver.tsv");
    ASSERT_EQ(rows.size(), 12U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 10, raw.empty() ? string() : raw[0]);
        if (row.size() < 10) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const digest_algorithm algorithm = digest_of(row[2]);
        const byte_vector message = bytes(row[7]);
        const byte_vector digest = digest_of(algorithm, message);
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(bigint::from_bytes(bytes(row[5]).view()));
        writer.write_integer(bigint::from_bytes(bytes(row[6]).view()));
        writer.end_sequence();
        const optional<rsa_public_key> key = rsa_public_key::parse(writer.finish().view());
        const bool expected = row[9] == "1";
        bool actual = false;
        if (key) {
            const byte_vector signature = bytes(row[8]);
            if (row[1] == "pkcs1v1.5") {
                actual = key->verify_pkcs1(algorithm, digest.view(), signature.view());
            } else {
                actual = key->verify_pss(algorithm, algorithm, digest.view(), signature.view(),
                                         static_cast<size_t>(to_uint64(row[4].view())));
            }
        }
        EXPECT_EQ(actual, expected);
    }
}

TEST(AcvpEddsa, SigVer) {
    const vector<vector<string>> rows = load_rows("eddsa_sigver.tsv");
    ASSERT_EQ(rows.size(), 10U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 6, raw.empty() ? string() : raw[0]);
        if (row.size() < 6) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const byte_vector message = bytes(row[3]);
        const byte_vector signature = bytes(row[4]);
        bool ok = false;
        bool actual = false;
        if (row[1] == "ED-25519") {
            const array<byte_t, 32> public_key = fixed_array<32>(row[2], ok);
            actual = ok && ed25519::verify(public_key, message.view(), signature.view());
        } else {
            const array<byte_t, 57> public_key = fixed_array<57>(row[2], ok);
            actual = ok && ed448::verify(public_key, message.view(), signature.view());
        }
        EXPECT_EQ(actual, row[5] == "1");
    }
}

TEST(AcvpEddsa, SigGen) {
    const vector<vector<string>> rows = load_rows("eddsa_siggen.tsv");
    ASSERT_EQ(rows.size(), 42U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 6, raw.empty() ? string() : raw[0]);
        if (row.size() < 6) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const byte_vector message = bytes(row[4]);
        const byte_vector expected = bytes(row[5]);
        bool ok = false;
        byte_vector actual;
        if (row[1] == "ED-25519") {
            const array<byte_t, 32> seed = fixed_array<32>(row[2], ok);
            if (ok) {
                const array<byte_t, 64> signature = ed25519::sign(seed, message.view());
                actual.assign(signature.begin(), signature.end());
            }
        } else {
            const array<byte_t, 57> seed = fixed_array<57>(row[2], ok);
            if (ok) {
                const ed448_signature signature = ed448::sign(seed, message.view());
                actual.assign(signature.begin(), signature.end());
            }
        }
        expect_bytes(actual, expected, "eddsa siggen");
    }
}
