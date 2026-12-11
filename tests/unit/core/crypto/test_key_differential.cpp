#include <NeForce/core/container/map.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/digest.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/signature.hpp>
#include <gtest/gtest.h>
#include "vec_crypto_util.hpp"
using namespace neforce;

namespace {
    constexpr string_view rsa_prefix = "tests/resource/vectors/rsa/keys/";
    constexpr string_view key_prefix = "tests/resource/vectors/key/";
    constexpr string_view ecc_table = "tests/resource/vectors/ecc/ecc_keys.tsv";

    struct ec_entry {
        string curve;
        string sec1;
        string spki;
    };

    const map<string, ec_entry>& ec_keys() {
        static const map<string, ec_entry> table = [] {
            map<string, ec_entry> result;
            for (const veccrypto::table_row& row: veccrypto::load_table(ecc_table)) {
                result[row.at(1)] = ec_entry{row.at(0), row.at(2), row.at(5)};
            }
            return result;
        }();
        return table;
    }

    optional<byte_vector> read(const string& relative) {
        byte_vector data;
        if (!veccrypto::read_binary(relative, data)) {
            return none;
        }
        return data;
    }

    optional<public_key> load_public(const string& family, const string& key) {
        optional<byte_vector> der;
        if (family == "rsa") {
            der = read(string(rsa_prefix) + key + "_spki.der");
        } else if (family == "ed25519") {
            der = read(string(key_prefix) + key + "_spki.der");
        } else {
            const auto found = ec_keys().find(key);
            if (found == ec_keys().end()) {
                return none;
            }
            der = veccrypto::hex(found->second.spki);
        }
        if (!der) {
            return none;
        }
        return public_key::parse(der->view());
    }

    optional<private_key> load_private(const string& family, const string& key) {
        optional<byte_vector> der;
        if (family == "rsa") {
            der = read(string(rsa_prefix) + key + "_pkcs8.der");
        } else if (family == "ed25519") {
            der = read(string(key_prefix) + key + "_pkcs8.der");
        } else {
            const auto found = ec_keys().find(key);
            if (found == ec_keys().end()) {
                return none;
            }
            der = veccrypto::hex(found->second.sec1);
        }
        if (!der) {
            return none;
        }
        return private_key::parse(der->view());
    }

    bool known_family(const string& family) { return family == "rsa" || family == "ec" || family == "ed25519"; }
} // namespace


TEST(KeyDispatchDifferentialTest, ParsesSubjectPublicKeyInfoAndPrivateKeys) {
    struct key_case {
        string_view family;
        string_view key;
    };
    const key_case cases[] = {
            {"rsa", "rsa2048a"},   {"rsa", "rsa3072"},    {"rsa", "rsa4096"},       {"ec", "secp256r1-0"},
            {"ec", "secp384r1-0"}, {"ec", "secp521r1-0"}, {"ed25519", "ed25519_0"}, {"ed25519", "ed25519_1"},
    };
    for (const key_case& item: cases) {
        SCOPED_TRACE((string(item.family) + "/" + item.key).data());
        const optional<public_key> public_value = load_public(item.family, item.key);
        ASSERT_TRUE(public_value.has_value());
        EXPECT_TRUE(public_value->is_valid());
        const optional<private_key> private_value = load_private(item.family, item.key);
        ASSERT_TRUE(private_value.has_value());
        EXPECT_TRUE(private_value->is_valid());
        EXPECT_EQ(public_value->type(), private_value->type());
        const public_key derived = private_value->corresponding_public_key();
        EXPECT_TRUE(derived.is_valid());
        EXPECT_EQ(derived.type(), public_value->type());
        if (item.family[0] == 'r') {
            const string expected = item.key;
            const optional<rsa_public_key> rsa_key = public_value->as_rsa();
            ASSERT_TRUE(rsa_key.has_value());
            EXPECT_EQ(rsa_key->bit_length(), static_cast<size_t>(to_uint64(expected.substr(3).view())));
            EXPECT_FALSE(public_value->as_ec().has_value());
            EXPECT_FALSE(public_value->as_ed25519().has_value());
        } else if (string(item.family) == "ec") {
            const optional<ec_public_key> ec_key = public_value->as_ec();
            ASSERT_TRUE(ec_key.has_value());
            const optional<ec_public_key> derived_ec = derived.as_ec();
            ASSERT_TRUE(derived_ec.has_value());
            EXPECT_EQ(veccrypto::to_hex(ec_key->encode()), veccrypto::to_hex(derived_ec->encode()));
            EXPECT_FALSE(public_value->as_rsa().has_value());
        } else {
            const optional<ed25519_public_key> ed_key = public_value->as_ed25519();
            ASSERT_TRUE(ed_key.has_value());
            EXPECT_EQ(ed_key->size(), 32U);
            EXPECT_FALSE(public_value->as_rsa().has_value());
        }
    }
}

TEST(KeyDispatchDifferentialTest, PemPrivateKeysMatchDer) {
    const optional<byte_vector> pem_bytes = read(string(key_prefix) + "ed25519_0_pkcs8.pem");
    ASSERT_TRUE(pem_bytes.has_value());
    const string_view pem(reinterpret_cast<const char*>(pem_bytes->data()), pem_bytes->size());
    const optional<private_key> from_pem = private_key::parse_pem(pem);
    ASSERT_TRUE(from_pem.has_value());
    EXPECT_EQ(from_pem->type(), public_key::algorithm::ed25519);
    const optional<private_key> from_der = load_private("ed25519", "ed25519_0");
    ASSERT_TRUE(from_der.has_value());
    const byte_t message[] = {1, 2, 3};
    const byte_vector pem_signature = from_pem->sign(signature_algorithm::ed25519, const_byte_view(message, 3));
    const byte_vector der_signature = from_der->sign(signature_algorithm::ed25519, const_byte_view(message, 3));
    EXPECT_EQ(veccrypto::to_hex(pem_signature), veccrypto::to_hex(der_signature));
    EXPECT_FALSE(private_key::parse_pem(string_view("garbage")).has_value());
    EXPECT_FALSE(private_key::parse(const_byte_view()).has_value());
    const private_key empty;
    EXPECT_FALSE(empty.is_valid());
    EXPECT_THROW(static_cast<void>(empty.sign(signature_algorithm::ed25519, const_byte_view())), value_exception);
}

TEST(KeyDispatchDifferentialTest, PythonSignedMessagesVerifyAndDeterministicSignaturesMatch) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/key/key_signatures.tsv");
    ASSERT_FALSE(rows.empty());
    map<string, optional<public_key>> publics;
    map<string, optional<private_key>> privates;
    size_t verified = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(0).data());
        const string& family = row.at(1);
        const string& key_name = row.at(2);
        ASSERT_TRUE(known_family(family));
        const optional<signature_algorithm> algorithm =
                signature_algorithm_from_name(string_view(row.at(3).data(), row.at(3).size()));
        ASSERT_TRUE(algorithm.has_value()) << row.at(3).data();
        const string map_key = family + "/" + key_name;
        if (publics.find(map_key) == publics.end()) {
            publics[map_key] = load_public(family, key_name);
            privates[map_key] = load_private(family, key_name);
        }
        ASSERT_TRUE(publics[map_key].has_value());
        ASSERT_TRUE(privates[map_key].has_value());
        const byte_vector message = veccrypto::hex(row.at(4));
        const byte_vector signature = veccrypto::hex(row.at(5));
        const bool expect = row.at(7) == "1";
        EXPECT_EQ(publics[map_key]->verify(*algorithm, message.view(), signature.view()), expect);
        if (row.at(6) == "exact" && expect) {
            const byte_vector produced = privates[map_key]->sign(*algorithm, message.view());
            EXPECT_EQ(veccrypto::to_hex(produced), veccrypto::to_hex(signature));
        }
        if (expect) {
            ++verified;
            if (row.at(6) == "exact") {
                const byte_vector repeated = privates[map_key]->sign(*algorithm, message.view());
                EXPECT_TRUE(publics[map_key]->verify(*algorithm, message.view(), repeated.view()));
            }
            if (!message.empty()) {
                byte_vector changed = message;
                changed[0] ^= 0x01;
                EXPECT_FALSE(publics[map_key]->verify(*algorithm, changed.view(), signature.view()));
            }
        } else {
            ++rejected;
        }
    }
    EXPECT_GT(verified, 60U);
    EXPECT_GT(rejected, 20U);
}

TEST(KeyDispatchDifferentialTest, RejectsAlgorithmFamilyMismatches) {
    const optional<private_key> ed_key = load_private("ed25519", "ed25519_0");
    ASSERT_TRUE(ed_key.has_value());
    EXPECT_THROW(static_cast<void>(ed_key->sign(signature_algorithm::rsa_pkcs1_sha256, const_byte_view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(ed_key->sign(signature_algorithm::ecdsa_secp256r1_sha256, const_byte_view())),
                 value_exception);
    const optional<private_key> ec_key = load_private("ec", "secp256r1-0");
    ASSERT_TRUE(ec_key.has_value());
    EXPECT_THROW(static_cast<void>(ec_key->sign(signature_algorithm::rsa_pkcs1_sha256, const_byte_view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(ec_key->sign(signature_algorithm::ed25519, const_byte_view())), value_exception);
    EXPECT_THROW(static_cast<void>(ec_key->sign(signature_algorithm::ecdsa_secp384r1_sha384, const_byte_view())),
                 value_exception);
    const optional<public_key> rsa_public = load_public("rsa", "rsa2048a");
    const optional<public_key> ec_public = load_public("ec", "secp256r1-0");
    const optional<public_key> ed_public = load_public("ed25519", "ed25519_0");
    ASSERT_TRUE(rsa_public && ec_public && ed_public);
    const byte_vector message(4, 0x11);
    const byte_vector signature(64, 0x22);
    EXPECT_FALSE(rsa_public->verify(signature_algorithm::ed25519, message.view(), signature.view()));
    EXPECT_FALSE(rsa_public->verify(signature_algorithm::ecdsa_secp256r1_sha256, message.view(), signature.view()));
    EXPECT_FALSE(ec_public->verify(signature_algorithm::rsa_pkcs1_sha256, message.view(), signature.view()));
    EXPECT_FALSE(ec_public->verify(signature_algorithm::ecdsa_secp384r1_sha384, message.view(), signature.view()));
    EXPECT_FALSE(ed_public->verify(signature_algorithm::rsa_pkcs1_sha256, message.view(), signature.view()));
    EXPECT_FALSE(ed_public->verify(signature_algorithm::ed25519, message.view(), signature.view()));
    const public_key invalid;
    EXPECT_FALSE(invalid.verify(signature_algorithm::ed25519, message.view(), signature.view()));
    EXPECT_EQ(invalid.type(), public_key::algorithm::rsa);
}

TEST(KeyDispatchDifferentialTest, RsaSignerRejectsEcdsaAlgorithms) {
    const optional<private_key> rsa_key = load_private("rsa", "rsa2048a");
    ASSERT_TRUE(rsa_key.has_value());
    EXPECT_THROW(static_cast<void>(rsa_key->sign(signature_algorithm::ecdsa_secp256r1_sha256, const_byte_view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(rsa_key->sign(signature_algorithm::ed25519, const_byte_view())), value_exception);
}

TEST(KeyDispatchDifferentialTest, EcdsaDerSignatureRejections) {
    const optional<public_key> ec_public = load_public("ec", "secp256r1-0");
    const optional<private_key> ec_private = load_private("ec", "secp256r1-0");
    ASSERT_TRUE(ec_public && ec_private);
    const byte_vector message(7, 0x5A);
    const byte_vector der = ec_private->sign(signature_algorithm::ecdsa_secp256r1_sha256, message.view());
    EXPECT_TRUE(ec_public->verify(signature_algorithm::ecdsa_secp256r1_sha256, message.view(), der.view()));
    EXPECT_FALSE(ec_public->verify(signature_algorithm::ecdsa_secp256r1_sha256, message.view(),
                                   const_byte_view(der.data(), der.size() - 1)));
    byte_vector trailing = der;
    trailing.push_back(0x00);
    EXPECT_FALSE(ec_public->verify(signature_algorithm::ecdsa_secp256r1_sha256, message.view(), trailing.view()));
    byte_vector zero_component = der;
    zero_component[zero_component.size() - 1] = 0x00;
    EXPECT_FALSE(ec_public->verify(signature_algorithm::ecdsa_secp256r1_sha256, message.view(), zero_component.view()));
}

TEST(SignatureMetadataDifferentialTest, NamesTraitsAndLookup) {
    struct entry {
        signature_algorithm algorithm;
        string_view name;
        digest_algorithm digest;
        bool pss;
        bool ecdsa;
        bool eddsa;
    };
    constexpr entry entries[] = {
            {signature_algorithm::rsa_pkcs1_sha256, "rsa_pkcs1_sha256", digest_algorithm::sha256, false, false, false},
            {signature_algorithm::rsa_pkcs1_sha384, "rsa_pkcs1_sha384", digest_algorithm::sha384, false, false, false},
            {signature_algorithm::rsa_pkcs1_sha512, "rsa_pkcs1_sha512", digest_algorithm::sha512, false, false, false},
            {signature_algorithm::ecdsa_secp256r1_sha256, "ecdsa_secp256r1_sha256", digest_algorithm::sha256, false,
             true, false},
            {signature_algorithm::ecdsa_secp384r1_sha384, "ecdsa_secp384r1_sha384", digest_algorithm::sha384, false,
             true, false},
            {signature_algorithm::ecdsa_secp521r1_sha512, "ecdsa_secp521r1_sha512", digest_algorithm::sha512, false,
             true, false},
            {signature_algorithm::rsa_pss_rsae_sha256, "rsa_pss_rsae_sha256", digest_algorithm::sha256, true, false,
             false},
            {signature_algorithm::rsa_pss_rsae_sha384, "rsa_pss_rsae_sha384", digest_algorithm::sha384, true, false,
             false},
            {signature_algorithm::rsa_pss_rsae_sha512, "rsa_pss_rsae_sha512", digest_algorithm::sha512, true, false,
             false},
            {signature_algorithm::ed25519, "ed25519", digest_algorithm::sha512, false, false, true},
    };
    for (const entry& item: entries) {
        SCOPED_TRACE(item.name.data());
        EXPECT_EQ(signature_algorithm_traits(item.algorithm).digest, item.digest);
        EXPECT_EQ(signature_algorithm_traits(item.algorithm).requires_pss, item.pss);
        EXPECT_EQ(signature_algorithm_traits(item.algorithm).is_ecdsa, item.ecdsa);
        EXPECT_EQ(signature_algorithm_traits(item.algorithm).is_eddsa, item.eddsa);
        EXPECT_EQ(signature_algorithm_name(item.algorithm), item.name);
        const optional<signature_algorithm> found = signature_algorithm_from_name(item.name);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(*found, item.algorithm);
        string upper;
        for (const char value: item.name) {
            upper.push_back(value >= 'a' && value <= 'z' ? static_cast<char>(value - 'a' + 'A') : value);
        }
        const optional<signature_algorithm> upper_found =
                signature_algorithm_from_name(string_view(upper.data(), upper.size()));
        ASSERT_TRUE(upper_found.has_value());
        EXPECT_EQ(*upper_found, item.algorithm);
    }
    EXPECT_EQ(signature_algorithm_traits(static_cast<signature_algorithm>(0xFFFF)).digest, digest_algorithm::sha256);
    EXPECT_EQ(signature_algorithm_name(static_cast<signature_algorithm>(0xFFFF)), string_view("unknown"));
    EXPECT_FALSE(signature_algorithm_from_name(string_view("rsa_pkcs1_sha1")).has_value());
    EXPECT_FALSE(signature_algorithm_from_name(string_view()).has_value());
}

TEST(DigestMetadataDifferentialTest, SizesAndNames) {
    EXPECT_EQ(digest_size(digest_algorithm::sha1), 20U);
    EXPECT_EQ(digest_size(digest_algorithm::sha256), 32U);
    EXPECT_EQ(digest_size(digest_algorithm::sha384), 48U);
    EXPECT_EQ(digest_size(digest_algorithm::sha512), 64U);
    EXPECT_EQ(digest_size(static_cast<digest_algorithm>(0xFF)), 0U);
    EXPECT_EQ(digest_name(digest_algorithm::sha1), string_view("sha1"));
    EXPECT_EQ(digest_name(digest_algorithm::sha256), string_view("sha256"));
    EXPECT_EQ(digest_name(digest_algorithm::sha384), string_view("sha384"));
    EXPECT_EQ(digest_name(digest_algorithm::sha512), string_view("sha512"));
    EXPECT_EQ(digest_name(static_cast<digest_algorithm>(0xFF)), string_view("unknown"));
}
