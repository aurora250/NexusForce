#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <helper/vec_crypto_util.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    constexpr string_view cert_prefix = "tests/resource/vectors/x509/certs/";

    string expected_serial(const string& hex) {
        string text = hex;
        size_t start = 0;
        while (start + 2 < text.size() && text.compare(start, 2, "00") == 0) {
            start += 2;
        }
        text = text.substr(start);
        if (text.size() % 2 != 0) {
            text.insert(text.begin(), '0');
        }
        for (char& value: text) {
            if (value >= 'a' && value <= 'f') {
                value = static_cast<char>(value - 'a' + 'A');
            }
        }
        return text;
    }
} // namespace


TEST(X509DifferentialTest, PythonGeneratedCertificatePropertyMatrix) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/x509/certs.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(0).data());
        const optional<x509_cert> parsed = veccrypto::load_cert(row.at(0));
        ASSERT_TRUE(parsed.has_value());
        const x509_cert& cert = *parsed;
        EXPECT_TRUE(cert.is_valid());
        EXPECT_EQ(cert.version(), static_cast<uint32_t>(to_uint32(row.at(1).view())) + 1);
        EXPECT_EQ(cert.serial_number(), expected_serial(row.at(2)));
        EXPECT_EQ(cert.is_ca(), row.at(3) == "1");
        EXPECT_EQ(cert.has_path_len_constraint(), row.at(4) == "1");
        if (row.at(4) == "1") {
            EXPECT_EQ(cert.path_len_constraint(), static_cast<uint32_t>(to_uint32(row.at(5).data())));
        }
        EXPECT_EQ(cert.key_cert_sign(), row.at(6) == "1");
        EXPECT_EQ(cert.has_subject_alt_name(), row.at(7) == "1");
        EXPECT_EQ(string::join(cert.dns_names(), ","), row.at(8));
        EXPECT_EQ(string::join(cert.ip_addresses(), ","), row.at(9));
        EXPECT_EQ(string::join(cert.email_addresses(), ","), row.at(10));
        EXPECT_EQ(string::join(cert.uri_names(), ","), row.at(11));
        EXPECT_EQ(cert.has_extended_key_usage(), row.at(12) == "1");
        EXPECT_EQ(cert.permits_purpose(x509_purpose::server_auth), row.at(13) == "1");
        EXPECT_EQ(cert.permits_purpose(x509_purpose::client_auth), row.at(14) == "1");
        EXPECT_TRUE(cert.permits_purpose(x509_purpose::any));
        EXPECT_EQ(cert.has_name_constraints(), row.at(15) == "1");
        EXPECT_EQ(cert.has_unknown_critical_extension(), row.at(16) == "1");
        EXPECT_EQ(cert.subject().common_name(), row.at(17));
        EXPECT_LT(cert.not_before(), cert.not_after());
        const byte_vector der = cert.der();
        byte_vector original;
        ASSERT_TRUE(veccrypto::read_binary(string(cert_prefix) + row.at(0) + ".der", original));
        EXPECT_EQ(to_hex(der), to_hex(original));
        EXPECT_EQ(cert.raw().size(), original.size());
        const optional<public_key> spki = public_key::parse(cert.subject_public_key_info().view());
        ASSERT_TRUE(spki.has_value());
    }
}

TEST(X509DifferentialTest, SignatureVerificationAcrossAlgorithms) {
    struct relation {
        const char* subject;
        const char* issuer;
        bool expected;
    };
    const relation relations[] = {
            {"root_rsa", "root_rsa", true},         {"root_ec", "root_ec", true},
            {"root_ed25519", "root_ed25519", true}, {"root_pss", "root_pss", true},
            {"inter_a", "root_rsa", true},          {"leaf_ok", "inter_a", true},
            {"leaf_ok", "root_rsa", false},         {"leaf_forged", "inter_a", false},
            {"leaf_pss_signed", "root_pss", true},  {"leaf_ec", "root_ec", true},
            {"leaf_ed25519", "root_ed25519", true}, {"leaf_nc_ok", "inter_nc", true},
            {"leaf_ec", "root_rsa", false},         {"leaf_ok", "leaf_ok", false},
    };
    for (const relation& item: relations) {
        SCOPED_TRACE((string(item.subject) + " by " + item.issuer).data());
        const optional<x509_cert> subject = veccrypto::load_cert(item.subject);
        const optional<x509_cert> issuer = veccrypto::load_cert(item.issuer);
        ASSERT_TRUE(subject.has_value());
        ASSERT_TRUE(issuer.has_value());
        EXPECT_EQ(subject->verify_signature(*issuer), item.expected);
    }
    const optional<x509_cert> root = veccrypto::load_cert("root_rsa");
    const optional<x509_cert> leaf = veccrypto::load_cert("leaf_ok");
    ASSERT_TRUE(root && leaf);
    EXPECT_TRUE(root->is_self_signed());
    EXPECT_FALSE(leaf->is_self_signed());
    EXPECT_FALSE(root->verify_signature(*leaf));
}

TEST(X509DifferentialTest, NameConstraintsPermitMatrix) {
    const optional<x509_cert> nc = veccrypto::load_cert("inter_nc");
    const optional<x509_cert> plain_ca = veccrypto::load_cert("inter_a");
    ASSERT_TRUE(nc && plain_ca);
    struct permit_case {
        const x509_cert* parent;
        const char* child;
        bool expected;
    };
    const permit_case cases[] = {
            {&*nc, "leaf_nc_ok", true},       {&*nc, "leaf_nc_violation", false}, {&*nc, "leaf_nc_excluded", false},
            {&*nc, "leaf_cn_under_nc", true}, {&*nc, "leaf_cn_only", false},      {&*plain_ca, "leaf_ok", true},
    };
    for (const permit_case& item: cases) {
        SCOPED_TRACE(item.child);
        const optional<x509_cert> child = veccrypto::load_cert(item.child);
        ASSERT_TRUE(child.has_value());
        EXPECT_EQ(item.parent->permits_certificate(*child), item.expected);
    }
}

TEST(X509DifferentialTest, RejectsMutatedDer) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/x509/mutations.tsv");
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(0).data());
        const byte_vector der = veccrypto::hex(row.at(1));
        const optional<x509_cert> parsed = x509_cert::parse(der.view());
        if (row.at(2) == "1") {
            EXPECT_TRUE(parsed.has_value());
            ++accepted;
        } else {
            EXPECT_FALSE(parsed.has_value());
            ++rejected;
        }
    }
    EXPECT_GT(accepted, 3U);
    EXPECT_GT(rejected, 30U);
}

TEST(X509DifferentialTest, PemRoundTripAndRejections) {
    for (const char* name: {"root_rsa", "inter_a", "leaf_ok", "leaf_ec", "leaf_ed25519"}) {
        SCOPED_TRACE(name);
        const optional<x509_cert> cert = veccrypto::load_cert(name);
        ASSERT_TRUE(cert.has_value());
        const string pem = cert->pem();
        const optional<x509_cert> decoded = x509_cert::parse_pem(string_view(pem.data(), pem.size()));
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(to_hex(decoded->der()), to_hex(cert->der()));
        string wrong_label(pem.data(), pem.size());
        const size_t position = wrong_label.find("BEGIN CERTIFICATE");
        ASSERT_NE(position, string::npos);
        wrong_label.replace(position, 17, "BEGIN PRIVATE KEY");
        EXPECT_FALSE(x509_cert::parse_pem(string_view(wrong_label.data(), wrong_label.size())).has_value());
    }
    EXPECT_FALSE(x509_cert::parse_pem(string_view("not a certificate")).has_value());
    EXPECT_FALSE(x509_cert::parse_pem(string_view()).has_value());
    EXPECT_FALSE(x509_cert::parse(const_byte_view()).has_value());
    const byte_vector garbage = {0x30, 0x03, 0x02, 0x01, 0x01};
    EXPECT_FALSE(x509_cert::parse(garbage.view()).has_value());
    const x509_cert empty;
    EXPECT_FALSE(empty.is_valid());
    EXPECT_TRUE(empty.der().empty());
    EXPECT_FALSE(empty.verify_signature(empty));
    EXPECT_EQ(empty.version(), 0U);
}

TEST(X509DifferentialTest, ExtensionsReflectDeclaredPurposeAndNames) {
    const optional<x509_cert> leaf = veccrypto::load_cert("leaf_ok");
    ASSERT_TRUE(leaf.has_value());
    EXPECT_TRUE(leaf->has_subject_alt_name());
    const vector<string> names = leaf->dns_names();
    ASSERT_EQ(names.size(), 2U);
    EXPECT_EQ(names[0], string("www.example.com"));
    EXPECT_EQ(names[1], string("example.com"));
    EXPECT_TRUE(leaf->permits_purpose(x509_purpose::server_auth));
    EXPECT_FALSE(leaf->permits_purpose(x509_purpose::client_auth));
    EXPECT_FALSE(leaf->has_unknown_critical_extension());
    EXPECT_FALSE(leaf->is_ca());
    const optional<x509_cert> ip = veccrypto::load_cert("leaf_ip");
    ASSERT_TRUE(ip.has_value());
    const vector<string> addresses = ip->ip_addresses();
    ASSERT_EQ(addresses.size(), 2U);
    EXPECT_EQ(addresses[0], string("192.0.2.1"));
    EXPECT_EQ(addresses[1], string("2001:db8::1"));
    EXPECT_TRUE(ip->dns_names().empty());
    const optional<x509_cert> unknown = veccrypto::load_cert("leaf_unknown_critical");
    ASSERT_TRUE(unknown.has_value());
    EXPECT_TRUE(unknown->has_unknown_critical_extension());
}

TEST(X509DifferentialTest, RejectsEd25519SignatureAlgorithmParameters) {
    const optional<x509_cert> valid = veccrypto::load_cert("root_ed25519");
    ASSERT_TRUE(valid.has_value());
    EXPECT_TRUE(valid->verify_signature(*valid));

    const optional<x509_cert> mutated = veccrypto::load_cert("root_ed25519_params");
    ASSERT_TRUE(mutated.has_value());
    EXPECT_FALSE(mutated->verify_signature(*mutated));
    EXPECT_FALSE(mutated->is_self_signed());
}

TEST(X509DifferentialTest, RejectsInvalidEd25519SubjectPublicKey) {
    byte_vector der;
    ASSERT_TRUE(veccrypto::read_binary("tests/resource/vectors/x509/certs/root_ed25519.der", der));
    const optional<x509_cert> original = x509_cert::parse(der.view());
    ASSERT_TRUE(original.has_value());
    const optional<public_key> original_spki = public_key::parse(original->subject_public_key_info().view());
    ASSERT_TRUE(original_spki.has_value());
    const optional<ed25519_public_key> original_key = original_spki->as_ed25519();
    ASSERT_TRUE(original_key.has_value());

    size_t key_position = der.size();
    for (size_t i = 0; i + original_key->size() <= der.size(); ++i) {
        bool equal = true;
        for (size_t j = 0; j < original_key->size(); ++j) {
            if (der[i + j] != (*original_key)[j]) {
                equal = false;
                break;
            }
        }
        if (equal) {
            key_position = i;
            break;
        }
    }
    ASSERT_LT(key_position, der.size());

    der[key_position] = 0x01;
    for (size_t i = 1; i < original_key->size(); ++i) {
        der[key_position + i] = 0x00;
    }
    const optional<x509_cert> mutated = x509_cert::parse(der.view());
    if (mutated.has_value()) {
        EXPECT_FALSE(mutated->subject_public_key().is_valid());
        EXPECT_FALSE(public_key::parse(mutated->subject_public_key_info().view()).has_value());
    }
}
