#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/ocsp.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <helper/utils.hpp>
#include <helper/vec_crypto_util.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    system_clock::time_point fixed_validation_time() {
        const datetime value = datetime::parse_ISO8601("2027-01-01T00:00:00");
        return system_clock::from_seconds(timestamp(value).second());
    }

    optional<x509_cert> read_fixture(const string_view name) {
        string relative = "tests/resource/crypto/";
        relative += name;
        const byte_vector pem = read_file(relative.view());
        if (pem.empty()) {
            return none;
        }
        return x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    }

    x509_verify_result verify_one(const x509_store& store, const x509_cert& leaf, const string_view hostname,
                                  const size_t max_depth = 8, const x509_purpose purpose = x509_purpose::any) {
        const vector<x509_cert> chain{leaf};
        return store.verify(chain, hostname, max_depth, purpose);
    }

    optional<byte_vector> read_vector_fixture(const string& relative) {
        byte_vector data;
        if (!veccrypto::read_binary(string("tests/resource/vectors/x509/") + relative, data)) {
            return none;
        }
        return data;
    }

    optional<crl> load_vector_crl(const string& name) {
        const optional<byte_vector> data = read_vector_fixture("crl/" + name + ".der");
        if (!data) {
            return none;
        }
        return crl::parse(data->view());
    }

    optional<ocsp_response> load_vector_ocsp(const string& name) {
        const optional<byte_vector> data = read_vector_fixture("ocsp/" + name + ".der");
        if (!data) {
            return none;
        }
        return ocsp_response::parse(data->view());
    }

    string bytes_to_string(const byte_vector& data) {
        return string(reinterpret_cast<const char*>(data.data()), data.size());
    }

    path coverage_temp_path(const char* name) {
        static int counter = 0;
        string file_name = "neforce_cov_x509_store_";
        file_name += to_string(++counter);
        file_name += "_";
        file_name += name;
        return path::temp_directory_path() / path(file_name.view());
    }

    x509_verify_error verify_store_case(const x509_cert& root, const vector<x509_cert>& chain, const vector<crl>& lists,
                                        const vector<ocsp_response>& responses, const x509_revocation_mode mode) {
        x509_store store;
        store.add_certificate(root);
        for (const crl& list: lists) {
            store.add_crl(list);
        }
        for (const ocsp_response& response: responses) {
            store.add_ocsp_response(response);
        }
        store.set_revocation_mode(mode);
        return store.verify(chain, string_view(), 8, x509_purpose::any).error;
    }

    byte_vector store_length_bytes(size_t length) {
        byte_vector out;
        if (length < 0x80) {
            out.push_back(static_cast<byte_t>(length));
            return out;
        }
        byte_t reversed[4];
        size_t count = 0;
        while (length != 0) {
            reversed[count++] = static_cast<byte_t>(length & 0xFF);
            length >>= 8;
        }
        out.push_back(static_cast<byte_t>(0x80 | count));
        for (size_t i = count; i > 0; --i) {
            out.push_back(reversed[i - 1]);
        }
        return out;
    }

    byte_vector store_tlv(const byte_t tag, const byte_vector& content) {
        byte_vector out;
        out.push_back(tag);
        const byte_vector length = store_length_bytes(content.size());
        out.insert(out.end(), length.begin(), length.end());
        out.insert(out.end(), content.begin(), content.end());
        return out;
    }

    byte_vector store_concat(const vector<byte_vector>& parts) {
        byte_vector out;
        for (const byte_vector& part: parts) {
            out.insert(out.end(), part.begin(), part.end());
        }
        return out;
    }

    byte_vector store_sequence_content(const byte_vector& content) { return store_tlv(0x30, content); }

    byte_vector store_sequence(const vector<byte_vector>& parts) { return store_sequence_content(store_concat(parts)); }

    byte_vector store_ascii(const string_view text) {
        byte_vector out;
        for (size_t i = 0; i < text.size(); ++i) {
            out.push_back(static_cast<byte_t>(text[i]));
        }
        return out;
    }

    byte_vector store_hex(const char* hex) { return from_hex(string_view(hex)).value(); }

    byte_vector store_name_attribute(const byte_vector& oid_content, const byte_vector& value) {
        return store_sequence({store_tlv(0x06, oid_content), store_tlv(0x0C, value)});
    }

    byte_vector store_rdn(const byte_vector& oid_content, const string_view value) {
        return store_tlv(0x31, store_name_attribute(oid_content, store_ascii(value)));
    }

    byte_vector store_algorithm() {
        return store_sequence({store_tlv(0x06, store_hex("2a864886f70d01010b")), store_tlv(0x05, {})});
    }

    byte_vector store_certificate_with_subject(const byte_vector& subject, const byte_t serial = 0x02,
                                               const vector<byte_vector>& extensions = {}) {
        const byte_vector algorithm = store_algorithm();
        vector<byte_vector> parts;
        parts.push_back(store_tlv(0xA0, store_tlv(0x02, {0x02})));
        parts.push_back(store_tlv(0x02, {serial}));
        parts.push_back(algorithm);
        parts.push_back(store_sequence({}));
        parts.push_back(store_sequence(
                {store_tlv(0x17, store_ascii("261130221904Z")), store_tlv(0x17, store_ascii("361127221904Z"))}));
        parts.push_back(subject);
        parts.push_back(store_sequence({}));
        if (!extensions.empty()) {
            parts.push_back(store_tlv(0xA3, store_sequence(extensions)));
        }
        return store_sequence({store_sequence(parts), algorithm, store_tlv(0x03, {0x00, 0x01, 0x02})});
    }

    byte_vector store_crl_extension(const byte_vector& oid_content, const byte_vector& value, const bool critical) {
        vector<byte_vector> parts;
        parts.push_back(store_tlv(0x06, oid_content));
        if (critical) {
            parts.push_back(store_tlv(0x01, {0xFF}));
        }
        parts.push_back(store_tlv(0x04, value));
        return store_sequence(parts);
    }

    byte_vector store_crl_der(const byte_vector& issuer_name, const byte_vector& serial_bytes,
                              const vector<byte_vector>& extensions, const char* this_update_text,
                              const char* next_update_text) {
        const byte_vector algorithm = store_algorithm();
        vector<byte_vector> tbs_parts;
        tbs_parts.push_back(store_tlv(0x02, {0x01}));
        tbs_parts.push_back(algorithm);
        tbs_parts.push_back(issuer_name);
        tbs_parts.push_back(store_tlv(0x17, store_ascii(this_update_text)));
        if (next_update_text != nullptr) {
            tbs_parts.push_back(store_tlv(0x17, store_ascii(next_update_text)));
        }
        vector<byte_vector> entry_parts;
        entry_parts.push_back(store_tlv(0x02, serial_bytes));
        entry_parts.push_back(store_tlv(0x17, store_ascii("261130221904Z")));
        tbs_parts.push_back(store_tlv(0x30, store_concat({store_sequence(entry_parts)})));
        if (!extensions.empty()) {
            tbs_parts.push_back(store_tlv(0xA0, store_sequence(extensions)));
        }
        return store_sequence({store_sequence(tbs_parts), algorithm, store_tlv(0x03, {0x00, 0x01, 0x02})});
    }

    byte_vector store_idp_indirect_extension() {
        return store_crl_extension(store_hex("551d1c"), store_sequence({store_tlv(0x84, {0xFF})}), true);
    }

    byte_vector store_indirect_issuer_root() {
        return store_sequence({store_rdn(store_hex("550403"), "NeForce Revocation Root CA"),
                               store_rdn(store_hex("55040a"), "NeForce")});
    }

    byte_vector store_serial_bytes_of(const x509_cert& certificate) {
        string text = certificate.serial_number();
        if (text.size() % 2 != 0) {
            text.insert(text.begin(), '0');
        }
        return from_hex(text.view()).value_or(byte_vector{});
    }
} // namespace


TEST(X509StoreTest, VerifiesTrustedSelfSignedCertificate) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP() << "tests/resource/test-server.crt not found";
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    x509_store store;
    store.add_certificate(*certificate);
    EXPECT_EQ(store.size(), 1u);
    const vector<x509_cert> chain{certificate.value()};
    EXPECT_TRUE(store.verify(chain, string_view("localhost")));
    EXPECT_TRUE(store.verify(chain, string_view()));
    const x509_verify_result mismatch = store.verify(chain, string_view("example.com"));
    EXPECT_EQ(mismatch.error, x509_verify_error::hostname_mismatch);
    EXPECT_FALSE(mismatch);
}

TEST(X509StoreTest, ReportsUntrustedRoot) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP();
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    x509_store empty;
    const vector<x509_cert> chain{certificate.value()};
    const x509_verify_result result = empty.verify(chain, string_view("localhost"));
    EXPECT_EQ(result.error, x509_verify_error::untrusted_root);
    EXPECT_FALSE(result);
}

TEST(X509StoreTest, RejectsEmptyChain) {
    x509_store store;
    const x509_verify_result result = store.verify(vector<x509_cert>(), string_view());
    EXPECT_EQ(result.error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, LoadsPemFile) {
    x509_store store;
    if (!store.load_file(path{"tests/resource/test-server.crt"})) {
        GTEST_SKIP() << "fixture not found";
    }
    EXPECT_EQ(store.size(), 1u);
}

TEST(X509StoreTest, EnforcesNameConstraints) {
    const optional<x509_cert> ca = read_fixture("ca_nc.crt");
    if (!ca) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*ca);

    const auto good = read_fixture("nc_good.crt");
    ASSERT_TRUE(good.has_value());
    EXPECT_TRUE(verify_one(store, *good, string_view("www.example.com")));
    EXPECT_TRUE(verify_one(store, *good, string_view(), 8, x509_purpose::server_auth));

    const auto common_name = read_fixture("nc_cn_good.crt");
    ASSERT_TRUE(common_name.has_value());
    EXPECT_TRUE(verify_one(store, *common_name, string_view()));
    EXPECT_EQ(verify_one(store, *common_name, string_view("host.example.com")).error,
              x509_verify_error::hostname_mismatch);

    const char* rejected[] = {"nc_bad_dns.crt", "nc_bad_excluded.crt", "nc_bad_email.crt", "nc_bad_uri.crt",
                              "nc_cn_bad.crt"};
    for (const char* name: rejected) {
        const auto leaf = read_fixture(name);
        ASSERT_TRUE(leaf.has_value()) << name;
        EXPECT_EQ(verify_one(store, *leaf, string_view()).error, x509_verify_error::invalid_chain) << name;
    }

    const auto bad_ip = read_fixture("nc_bad_ip.crt");
    ASSERT_TRUE(bad_ip.has_value());
    EXPECT_EQ(verify_one(store, *bad_ip, string_view("192.168.1.1")).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, NameConstraintsPropagateFromTrustAnchor) {
    const optional<x509_cert> root = read_fixture("root_nc2.crt");
    const optional<x509_cert> intermediate = read_fixture("nc_intermediate.crt");
    const optional<x509_cert> good = read_fixture("nc_chain_good.crt");
    const optional<x509_cert> bad = read_fixture("nc_chain_bad.crt");
    if (!root || !intermediate || !good || !bad) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    const vector<x509_cert> good_chain{*good, *intermediate};
    EXPECT_TRUE(store.verify(good_chain, string_view("ok.example.com")));
    const vector<x509_cert> bad_chain{*bad, *intermediate};
    EXPECT_EQ(store.verify(bad_chain, string_view("evil.com")).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, EnforcesExtendedKeyUsagePurpose) {
    const optional<x509_cert> ca = read_fixture("ca_nc.crt");
    const optional<x509_cert> client = read_fixture("eku_client.crt");
    const optional<x509_cert> unrestricted = read_fixture("no_eku.crt");
    if (!ca || !client || !unrestricted) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*ca);
    EXPECT_EQ(verify_one(store, *client, string_view("www.example.com"), 8, x509_purpose::server_auth).error,
              x509_verify_error::invalid_chain);
    EXPECT_TRUE(verify_one(store, *client, string_view("www.example.com"), 8, x509_purpose::client_auth));
    EXPECT_TRUE(verify_one(store, *unrestricted, string_view("www.example.com"), 8, x509_purpose::server_auth));
    EXPECT_TRUE(verify_one(store, *unrestricted, string_view("www.example.com"), 8, x509_purpose::client_auth));
}

TEST(X509StoreTest, EnforcesExtendedKeyUsageOnIssuer) {
    const optional<x509_cert> ca = read_fixture("ca_eku.crt");
    const optional<x509_cert> leaf = read_fixture("eku_ca_leaf.crt");
    if (!ca || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*ca);
    EXPECT_EQ(verify_one(store, *leaf, string_view("www.example.com"), 8, x509_purpose::server_auth).error,
              x509_verify_error::invalid_chain);
    EXPECT_TRUE(verify_one(store, *leaf, string_view("www.example.com"), 8, x509_purpose::client_auth));
}

TEST(X509StoreTest, EnforcesPathLenConstraintIncludingTrustAnchor) {
    const optional<x509_cert> root = read_fixture("root_pathlen.crt");
    const optional<x509_cert> intermediate = read_fixture("intermediate.crt");
    const optional<x509_cert> leaf = read_fixture("pathlen_leaf.crt");
    if (!root || !intermediate || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    const vector<x509_cert> chain{*leaf, *intermediate};
    EXPECT_EQ(store.verify(chain, string_view("leaf.example.com"), 1).error, x509_verify_error::invalid_chain);
    EXPECT_EQ(store.verify(chain, string_view("leaf.example.com"), 2).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, EnforcesMaxDepth) {
    const optional<x509_cert> root = read_fixture("root_pathlen.crt");
    const optional<x509_cert> intermediate = read_fixture("intermediate.crt");
    const optional<x509_cert> leaf = read_fixture("pathlen_leaf.crt");
    if (!root || !intermediate || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    const vector<x509_cert> chain{*leaf, *intermediate};
    EXPECT_EQ(store.verify(chain, string_view("leaf.example.com"), 0).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, TrustAnchorIsExemptFromBasicConstraintsAndKeyUsage) {
    const optional<x509_cert> anchor = read_fixture("root_nonca.crt");
    const optional<x509_cert> leaf = read_fixture("nonca_leaf.crt");
    if (!anchor || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_FALSE(anchor->is_ca());
    x509_store store;
    store.add_certificate(*anchor);
    EXPECT_TRUE(verify_one(store, *leaf, string_view("nonca.example.com")));
}

TEST(X509StoreTest, RejectsUnknownCriticalExtension) {
    const optional<x509_cert> ca = read_fixture("ca_nc.crt");
    const optional<x509_cert> leaf = read_fixture("unknown_critical.crt");
    if (!ca || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    ASSERT_TRUE(leaf->has_unknown_critical_extension());
    x509_store store;
    store.add_certificate(*ca);
    EXPECT_EQ(verify_one(store, *leaf, string_view()).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, RestrictsWildcardsToMultiLabelSuffixes) {
    const optional<x509_cert> anchor = read_fixture("root_nonca.crt");
    const optional<x509_cert> good = read_fixture("wc_good_nonca.crt");
    const optional<x509_cert> bad = read_fixture("wc_bad_nonca.crt");
    if (!anchor || !good || !bad) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*anchor);
    EXPECT_TRUE(verify_one(store, *good, string_view("a.example.com")));
    EXPECT_EQ(verify_one(store, *good, string_view("a.b.example.com")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *bad, string_view("a.com")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *bad, string_view("b.a.com")).error, x509_verify_error::hostname_mismatch);
}

TEST(X509StoreTest, MatchesCanonicalIpAddresses) {
    const optional<x509_cert> anchor = read_fixture("root_nonca.crt");
    const optional<x509_cert> ipv6 = read_fixture("ipv6_leaf.crt");
    const optional<x509_cert> ipv4 = read_fixture("ipv4_leaf.crt");
    if (!anchor || !ipv6 || !ipv4) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    ASSERT_EQ(ipv6->ip_addresses().size(), 2u);
    EXPECT_EQ(ipv6->ip_addresses()[0], string_view("::1"));
    EXPECT_EQ(ipv6->ip_addresses()[1], string_view("2001:db8::1"));
    x509_store store;
    store.add_certificate(*anchor);
    EXPECT_TRUE(verify_one(store, *ipv6, string_view("::1")));
    EXPECT_TRUE(verify_one(store, *ipv6, string_view("2001:db8::1")));
    EXPECT_TRUE(verify_one(store, *ipv4, string_view("192.168.0.1")));
    EXPECT_EQ(verify_one(store, *ipv4, string_view("192.168.0.2")).error, x509_verify_error::hostname_mismatch);
}

TEST(X509StoreTest, LoadsCertificateBundleContainingPrivateKeyText) {
    const byte_vector cert_pem = read_file("tests/resource/test-server.crt");
    const byte_vector key_pem = read_file("tests/resource/test-server.key");
    if (cert_pem.empty() || key_pem.empty()) {
        GTEST_SKIP() << "fixture not found";
    }
    string content(reinterpret_cast<const char*>(cert_pem.data()), cert_pem.size());
    content.append(reinterpret_cast<const char*>(key_pem.data()), key_pem.size());
    const path temporary = path::temp_directory_path() / path("neforce_x509_store_private_key_bundle.pem");
    ASSERT_TRUE(filesystem::create_and_write(temporary, content));
    x509_store store;
    const bool loaded = store.load_file(temporary);
    static_cast<void>(filesystem::remove(temporary));
    EXPECT_TRUE(loaded);
    EXPECT_EQ(store.size(), 1u);
}

TEST(X509StoreTest, SkipsMalformedPemBlocksWhenLoading) {
    x509_store store;
    if (!store.load_file(path{"tests/resource/crypto/bad_pem_bundle.pem"})) {
        GTEST_SKIP() << "fixture not found";
    }
    EXPECT_EQ(store.size(), 2u);
}


TEST(X509StoreTest, RejectsIssuerWithoutKeyCertSign) {
    const optional<x509_cert> anchor = read_fixture("root_nonca.crt");
    const optional<x509_cert> intermediate = read_fixture("inter_badku.crt");
    const optional<x509_cert> leaf = read_fixture("badku_leaf.crt");
    if (!anchor || !intermediate || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    ASSERT_TRUE(intermediate->is_ca());
    ASSERT_TRUE(intermediate->has_key_usage());
    EXPECT_FALSE(intermediate->key_cert_sign());
    x509_store store;
    store.add_certificate(*anchor);
    const vector<x509_cert> chain{*leaf, *intermediate};
    EXPECT_EQ(store.verify(chain, string_view("badku.example.com")).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, RejectsIssuerWithoutBasicConstraints) {
    const optional<x509_cert> anchor = read_fixture("root_nonca.crt");
    const optional<x509_cert> intermediate = read_fixture("inter_nobc.crt");
    const optional<x509_cert> leaf = read_fixture("nobc_leaf.crt");
    if (!anchor || !intermediate || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_FALSE(intermediate->is_ca());
    x509_store store;
    store.add_certificate(*anchor);
    const vector<x509_cert> chain{*leaf, *intermediate};
    EXPECT_EQ(store.verify(chain, string_view("nobc.example.com")).error, x509_verify_error::missing_basic_constraints);
}


TEST(X509StoreTest, EnforcesDirectoryNameConstraints) {
    const optional<x509_cert> ca = read_fixture("ca_dir.crt");
    const optional<x509_cert> good = read_fixture("dir_good.crt");
    const optional<x509_cert> bad = read_fixture("dir_bad.crt");
    const optional<x509_cert> excluded = read_fixture("dir_excluded.crt");
    if (!ca || !good || !bad || !excluded) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    ASSERT_TRUE(ca->has_name_constraints());
    x509_store store;
    store.add_certificate(*ca);
    EXPECT_TRUE(verify_one(store, *good, string_view("leaf.example")));
    EXPECT_EQ(verify_one(store, *bad, string_view()).error, x509_verify_error::invalid_chain);
    EXPECT_EQ(verify_one(store, *excluded, string_view()).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, EnforcesEmailMailboxConstraints) {
    const optional<x509_cert> ca = read_fixture("ca_email.crt");
    const optional<x509_cert> good = read_fixture("email_good.crt");
    const optional<x509_cert> bad_local = read_fixture("email_bad_local.crt");
    const optional<x509_cert> bad_other = read_fixture("email_bad_other.crt");
    const optional<x509_cert> excluded = read_fixture("email_excluded.crt");
    if (!ca || !good || !bad_local || !bad_other || !excluded) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*ca);
    EXPECT_TRUE(verify_one(store, *good, string_view()));
    EXPECT_EQ(verify_one(store, *bad_local, string_view()).error, x509_verify_error::invalid_chain);
    EXPECT_EQ(verify_one(store, *bad_other, string_view()).error, x509_verify_error::invalid_chain);
    EXPECT_EQ(verify_one(store, *excluded, string_view()).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, EnforcesEmailDomainConstraints) {
    const optional<x509_cert> ca = read_fixture("ca_email_domain.crt");
    const optional<x509_cert> good = read_fixture("email_domain_good.crt");
    const optional<x509_cert> exact = read_fixture("email_domain_exact.crt");
    const optional<x509_cert> other = read_fixture("email_domain_other.crt");
    if (!ca || !good || !exact || !other) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*ca);
    EXPECT_TRUE(verify_one(store, *good, string_view()));
    EXPECT_EQ(verify_one(store, *exact, string_view()).error, x509_verify_error::invalid_chain);
    EXPECT_EQ(verify_one(store, *other, string_view()).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, RejectsUnsupportedNameConstraintTypes) {
    const optional<x509_cert> ca = read_fixture("ca_unsupported_nc.crt");
    const optional<x509_cert> leaf = read_fixture("unsupported_nc_leaf.crt");
    if (!ca || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    ASSERT_TRUE(ca->has_name_constraints());
    x509_store store;
    store.add_certificate(*ca);
    EXPECT_EQ(verify_one(store, *leaf, string_view()).error, x509_verify_error::invalid_chain);
}


TEST(X509StoreTest, ReportsDefaultPathLoadStatistics) {
    x509_store store;
    x509_load_statistics stats;
    const bool loaded = store.load_default_paths(&stats);
    EXPECT_EQ(stats.loaded, store.size());
    EXPECT_GE(stats.certificates_seen, stats.loaded);
    EXPECT_EQ(stats.loaded + stats.parse_failures, stats.certificates_seen);
    if (!loaded) {
        EXPECT_TRUE(stats.store_errors + stats.enumeration_errors + stats.file_errors + stats.parse_failures > 0);
    }
}

TEST(X509StoreTest, RejectsCommonNameOnlyHostname) {
    const optional<x509_cert> ca = read_fixture("ca_nc.crt");
    const optional<x509_cert> leaf = read_fixture("nc_cn_good.crt");
    if (!ca || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    ASSERT_FALSE(leaf->has_subject_alt_name());
    x509_store store;
    store.add_certificate(*ca);
    EXPECT_EQ(verify_one(store, *leaf, string_view("host.example.com")).error, x509_verify_error::hostname_mismatch);
}

TEST(X509StoreTest, EnforcesNameConstraintsForSmtpUtf8Mailbox) {
    const optional<x509_cert> permit_ca = read_fixture("eai_ca_permit.crt");
    const optional<x509_cert> ascii_leaf = read_fixture("eai_leaf_ascii_permitted.crt");
    const optional<x509_cert> unicode_leaf = read_fixture("eai_leaf_unicode_other.crt");
    ASSERT_TRUE(permit_ca.has_value()) << "eai_ca_permit.crt";
    ASSERT_TRUE(ascii_leaf.has_value()) << "eai_leaf_ascii_permitted.crt";
    ASSERT_TRUE(unicode_leaf.has_value()) << "eai_leaf_unicode_other.crt";
    x509_store permit_store;
    permit_store.add_certificate(*permit_ca);
    EXPECT_TRUE(verify_one(permit_store, *ascii_leaf, string_view()));
    EXPECT_EQ(verify_one(permit_store, *unicode_leaf, string_view()).error, x509_verify_error::invalid_chain);

    const optional<x509_cert> excluded_ca = read_fixture("eai_ca_excluded.crt");
    const optional<x509_cert> excluded_leaf = read_fixture("eai_leaf_excluded.crt");
    if (excluded_ca && excluded_leaf) {
        x509_store excluded_store;
        excluded_store.add_certificate(*excluded_ca);
        EXPECT_EQ(verify_one(excluded_store, *excluded_leaf, string_view()).error, x509_verify_error::invalid_chain);
    }

    const optional<x509_cert> alabel_ca = read_fixture("eai_ca_alabel.crt");
    const optional<x509_cert> alabel_leaf = read_fixture("eai_leaf_alabel.crt");
    if (alabel_ca && alabel_leaf) {
        x509_store alabel_store;
        alabel_store.add_certificate(*alabel_ca);
        EXPECT_EQ(verify_one(alabel_store, *alabel_leaf, string_view()).error, x509_verify_error::invalid_chain);
    }
}

TEST(X509StoreTest, AppliesEmptyDirectoryNameConstraint) {
    const optional<x509_cert> permit_ca = read_fixture("empty_dir_permit_ca.crt");
    const optional<x509_cert> permit_leaf = read_fixture("empty_dir_permit_leaf.crt");
    ASSERT_TRUE(permit_ca.has_value()) << "empty_dir_permit_ca.crt";
    ASSERT_TRUE(permit_leaf.has_value()) << "empty_dir_permit_leaf.crt";
    ASSERT_TRUE(permit_ca->has_name_constraints());
    x509_store permit_store;
    permit_store.add_certificate(*permit_ca);
    EXPECT_TRUE(verify_one(permit_store, *permit_leaf, string_view()));

    const optional<x509_cert> excluded_ca = read_fixture("empty_dir_excluded_ca.crt");
    const optional<x509_cert> excluded_leaf = read_fixture("empty_dir_excluded_leaf.crt");
    ASSERT_TRUE(excluded_ca.has_value()) << "empty_dir_excluded_ca.crt";
    ASSERT_TRUE(excluded_leaf.has_value()) << "empty_dir_excluded_leaf.crt";
    x509_store excluded_store;
    excluded_store.add_certificate(*excluded_ca);
    EXPECT_EQ(verify_one(excluded_store, *excluded_leaf, string_view()).error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, TriesEveryIssuerWithTheSameSubject) {
    const optional<x509_cert> old_root = read_fixture("dup_root_old.crt");
    const optional<x509_cert> new_root = read_fixture("dup_root_new.crt");
    const optional<x509_cert> leaf = read_fixture("dup_leaf.crt");
    ASSERT_TRUE(old_root.has_value()) << "dup_root_old.crt";
    ASSERT_TRUE(new_root.has_value()) << "dup_root_new.crt";
    ASSERT_TRUE(leaf.has_value()) << "dup_leaf.crt";
    ASSERT_TRUE(old_root->subject().equals(new_root->subject()));
    x509_store store;
    store.add_certificate(*old_root);
    store.add_certificate(*new_root);
    EXPECT_TRUE(verify_one(store, *leaf, string_view()));

    x509_store stale;
    stale.add_certificate(*old_root);
    EXPECT_EQ(verify_one(stale, *leaf, string_view()).error, x509_verify_error::bad_signature);
}

TEST(X509StoreTest, LoadStatisticsStartsEmpty) {
    const x509_load_statistics stats;
    EXPECT_EQ(stats.certificates_seen, 0u);
    EXPECT_EQ(stats.loaded, 0u);
    EXPECT_EQ(stats.parse_failures, 0u);
    EXPECT_EQ(stats.enumeration_errors, 0u);
    EXPECT_EQ(stats.store_errors, 0u);
    EXPECT_EQ(stats.file_errors, 0u);
    EXPECT_TRUE(stats.complete);
}

TEST(X509StoreTest, DistrustsTrustAnchorAndDeduplicates) {
    const optional<x509_cert> root = read_fixture("root_nc2.crt");
    const optional<x509_cert> intermediate = read_fixture("nc_intermediate.crt");
    const optional<x509_cert> leaf = read_fixture("nc_chain_good.crt");
    if (!root || !intermediate || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    const vector<x509_cert> chain{*leaf, *intermediate};
    EXPECT_TRUE(store.verify(chain, string_view("ok.example.com")));
    EXPECT_EQ(store.distrusted_count(), 0u);
    EXPECT_FALSE(store.is_distrusted(*root));

    store.add_distrusted_certificate(*root);
    store.add_distrusted_certificate(*root);
    EXPECT_EQ(store.distrusted_count(), 1u);
    EXPECT_TRUE(store.is_distrusted(*root));
    EXPECT_EQ(store.verify(chain, string_view("ok.example.com")).error, x509_verify_error::distrusted);

    store.clear_distrusted_certificates();
    EXPECT_EQ(store.distrusted_count(), 0u);
    EXPECT_FALSE(store.is_distrusted(*root));
    EXPECT_TRUE(store.verify(chain, string_view("ok.example.com")));
}

TEST(X509StoreTest, DistrustsLeafAndIntermediateCertificates) {
    const optional<x509_cert> root = read_fixture("root_nc2.crt");
    const optional<x509_cert> intermediate = read_fixture("nc_intermediate.crt");
    const optional<x509_cert> leaf = read_fixture("nc_chain_good.crt");
    if (!root || !intermediate || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const vector<x509_cert> chain{*leaf, *intermediate};

    x509_store leaf_store;
    leaf_store.add_certificate(*root);
    leaf_store.add_distrusted_certificate(*leaf);
    EXPECT_EQ(leaf_store.verify(chain, string_view("ok.example.com")).error, x509_verify_error::distrusted);

    x509_store intermediate_store;
    intermediate_store.add_certificate(*root);
    intermediate_store.add_distrusted_certificate(*intermediate);
    EXPECT_EQ(intermediate_store.verify(chain, string_view("ok.example.com")).error, x509_verify_error::distrusted);
}

TEST(X509StoreTest, DistrustOverridesTrust) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP() << "tests/resource/test-server.crt not found";
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    x509_store store;
    store.add_certificate(*certificate);
    store.add_distrusted_certificate(*certificate);
    EXPECT_EQ(store.size(), 1u);
    EXPECT_EQ(store.distrusted_count(), 1u);
    const vector<x509_cert> chain{*certificate};
    EXPECT_EQ(store.verify(chain, string_view("localhost")).error, x509_verify_error::distrusted);
}

TEST(X509StoreTest, DistrustApiOnEmptyStore) {
    x509_store store;
    EXPECT_EQ(store.distrusted_count(), 0u);
    store.clear_distrusted_certificates();
    EXPECT_EQ(store.distrusted_count(), 0u);
    const x509_cert invalid;
    EXPECT_FALSE(store.is_distrusted(invalid));
    store.add_distrusted_certificate(invalid);
    EXPECT_EQ(store.distrusted_count(), 0u);
}

TEST(X509StoreTest, LoadFileHandlesEmptyMalformedAndDerInputs) {
    x509_store store;
    const path empty_file = coverage_temp_path("empty.der");
    ASSERT_TRUE(filesystem::create_and_write(empty_file, string{}));
    EXPECT_FALSE(store.load_file(empty_file));
    EXPECT_EQ(store.size(), 0u);
    static_cast<void>(filesystem::remove(empty_file));

    const path garbage_file = coverage_temp_path("garbage.der");
    ASSERT_TRUE(filesystem::create_and_write(garbage_file, string("not a certificate")));
    EXPECT_FALSE(store.load_file(garbage_file));
    EXPECT_EQ(store.size(), 0u);
    static_cast<void>(filesystem::remove(garbage_file));

    const optional<byte_vector> der = read_vector_fixture("certs/root_rsa.der");
    ASSERT_TRUE(der.has_value());
    const path der_file = coverage_temp_path("root.der");
    ASSERT_TRUE(filesystem::create_and_write(der_file, bytes_to_string(*der)));
    EXPECT_TRUE(store.load_file(der_file));
    EXPECT_EQ(store.size(), 1u);
    static_cast<void>(filesystem::remove(der_file));
}

TEST(X509StoreTest, LoadCrlFileHandlesEmptyPemDerAndMalformedInputs) {
    const optional<byte_vector> der = read_vector_fixture("crl/crl_leaf_revoked.der");
    ASSERT_TRUE(der.has_value());
    const string pem_crl = pem_encode("X509 CRL", der->view());
    const path dir = coverage_temp_path("crl_dir");
    static_cast<void>(filesystem::remove_all(dir));
    ASSERT_TRUE(filesystem::create_directories(dir));
    x509_store store;

    const path empty_file = dir / path("empty.pem");
    ASSERT_TRUE(filesystem::create_and_write(empty_file, string{}));
    EXPECT_FALSE(store.load_crl_file(empty_file));
    EXPECT_EQ(store.crl_count(), 0u);

    const path pem_file = dir / path("valid.pem");
    ASSERT_TRUE(filesystem::create_and_write(pem_file, pem_crl));
    EXPECT_TRUE(store.load_crl_file(pem_file));
    EXPECT_EQ(store.crl_count(), 1u);

    const string crl_label = pem_encode("CRL", der->view());
    const path label_file = dir / path("label.pem");
    ASSERT_TRUE(filesystem::create_and_write(label_file, crl_label));
    EXPECT_TRUE(store.load_crl_file(label_file));
    EXPECT_EQ(store.crl_count(), 2u);

    const string wrong_label = pem_encode("CERTIFICATE", der->view());
    const path wrong_file = dir / path("wrong.pem");
    ASSERT_TRUE(filesystem::create_and_write(wrong_file, wrong_label));
    EXPECT_FALSE(store.load_crl_file(wrong_file));
    EXPECT_EQ(store.crl_count(), 2u);

    const byte_vector invalid_der = {0x30, 0x00};
    const string invalid_pem = pem_encode("X509 CRL", invalid_der.view());
    const path invalid_file = dir / path("invalid.pem");
    ASSERT_TRUE(filesystem::create_and_write(invalid_file, invalid_pem));
    EXPECT_FALSE(store.load_crl_file(invalid_file));
    EXPECT_EQ(store.crl_count(), 2u);

    const string malformed_then_valid = string("-----BEGIN X509 CRL-----\n@@@\n-----END X509 CRL-----\n") + pem_crl;
    const path mixed_file = dir / path("mixed.pem");
    ASSERT_TRUE(filesystem::create_and_write(mixed_file, malformed_then_valid));
    EXPECT_TRUE(store.load_crl_file(mixed_file));
    EXPECT_EQ(store.crl_count(), 3u);

    const path der_file = dir / path("valid.der");
    ASSERT_TRUE(filesystem::create_and_write(der_file, bytes_to_string(*der)));
    EXPECT_TRUE(store.load_crl_file(der_file));
    EXPECT_EQ(store.crl_count(), 4u);

    const path bad_der_file = dir / path("bad.der");
    ASSERT_TRUE(filesystem::create_and_write(bad_der_file, string("not a crl")));
    EXPECT_FALSE(store.load_crl_file(bad_der_file));
    EXPECT_EQ(store.crl_count(), 4u);
    static_cast<void>(filesystem::remove_all(dir));
}

TEST(X509StoreTest, LoadOcspResponseFileHandlesEmptyPemDerAndMalformedInputs) {
    const optional<byte_vector> der = read_vector_fixture("ocsp/ocsp_good_sha256.der");
    ASSERT_TRUE(der.has_value());
    const string pem_response = pem_encode("OCSP RESPONSE", der->view());
    const path dir = coverage_temp_path("ocsp_dir");
    static_cast<void>(filesystem::remove_all(dir));
    ASSERT_TRUE(filesystem::create_directories(dir));
    x509_store store;

    const path empty_file = dir / path("empty.pem");
    ASSERT_TRUE(filesystem::create_and_write(empty_file, string{}));
    EXPECT_FALSE(store.load_ocsp_response_file(empty_file));
    EXPECT_EQ(store.ocsp_response_count(), 0u);

    const path pem_file = dir / path("valid.pem");
    ASSERT_TRUE(filesystem::create_and_write(pem_file, pem_response));
    EXPECT_TRUE(store.load_ocsp_response_file(pem_file));
    EXPECT_EQ(store.ocsp_response_count(), 1u);

    const string wrong_label = pem_encode("CERTIFICATE", der->view());
    const path wrong_file = dir / path("wrong.pem");
    ASSERT_TRUE(filesystem::create_and_write(wrong_file, wrong_label));
    EXPECT_FALSE(store.load_ocsp_response_file(wrong_file));
    EXPECT_EQ(store.ocsp_response_count(), 1u);

    const byte_vector invalid_der = {0x30, 0x00};
    const string invalid_pem = pem_encode("OCSP RESPONSE", invalid_der.view());
    const path invalid_file = dir / path("invalid.pem");
    ASSERT_TRUE(filesystem::create_and_write(invalid_file, invalid_pem));
    EXPECT_FALSE(store.load_ocsp_response_file(invalid_file));
    EXPECT_EQ(store.ocsp_response_count(), 1u);

    const string malformed_then_valid =
            string("-----BEGIN OCSP RESPONSE-----\n@@@\n-----END OCSP RESPONSE-----\n") + pem_response;
    const path mixed_file = dir / path("mixed.pem");
    ASSERT_TRUE(filesystem::create_and_write(mixed_file, malformed_then_valid));
    EXPECT_TRUE(store.load_ocsp_response_file(mixed_file));
    EXPECT_EQ(store.ocsp_response_count(), 2u);

    const path der_file = dir / path("valid.der");
    ASSERT_TRUE(filesystem::create_and_write(der_file, bytes_to_string(*der)));
    EXPECT_TRUE(store.load_ocsp_response_file(der_file));
    EXPECT_EQ(store.ocsp_response_count(), 3u);

    const path bad_der_file = dir / path("bad.der");
    ASSERT_TRUE(filesystem::create_and_write(bad_der_file, string("not a response")));
    EXPECT_FALSE(store.load_ocsp_response_file(bad_der_file));
    EXPECT_EQ(store.ocsp_response_count(), 3u);
    static_cast<void>(filesystem::remove_all(dir));
}

TEST(X509StoreTest, LoadDirectoryScansSupportedExtensions) {
    const byte_vector cert_pem = read_file("tests/resource/test-server.crt");
    ASSERT_FALSE(cert_pem.empty());
    const string cert_text = bytes_to_string(cert_pem);
    const path dir = coverage_temp_path("directory");
    static_cast<void>(filesystem::remove_all(dir));
    ASSERT_TRUE(filesystem::create_directories(dir));
    ASSERT_TRUE(filesystem::create_and_write(dir / path("a.crt"), cert_text));
    ASSERT_TRUE(filesystem::create_and_write(dir / path("b.PEM"), cert_text));
    ASSERT_TRUE(filesystem::create_and_write(dir / path("c.cer"), cert_text));
    ASSERT_TRUE(filesystem::create_and_write(dir / path("bad.crt"), string("invalid")));
    ASSERT_TRUE(filesystem::create_and_write(dir / path("note.txt"), cert_text));
    x509_store store;
    EXPECT_TRUE(store.load_directory(dir));
    EXPECT_EQ(store.size(), 3u);
    static_cast<void>(filesystem::remove_all(dir));
}

TEST(X509StoreTest, VerifiesOcspResponseSignaturesWithTrustedStore) {
    const optional<x509_cert> issuer = veccrypto::load_cert("inter_a");
    ASSERT_TRUE(issuer.has_value());
    x509_store empty_store;
    const ocsp_response invalid;
    const x509_verify_result invalid_result = empty_store.verify_ocsp_response_signature(invalid, *issuer);
    EXPECT_EQ(invalid_result.error, x509_verify_error::invalid_chain);
    EXPECT_FALSE(invalid_result);

    const optional<ocsp_response> good = load_vector_ocsp("ocsp_good_sha256");
    ASSERT_TRUE(good.has_value());
    const x509_verify_result good_result = empty_store.verify_ocsp_response_signature(*good, *issuer);
    EXPECT_EQ(good_result.error, x509_verify_error::ok);
    EXPECT_TRUE(good_result);

    const optional<ocsp_response> foreign = load_vector_ocsp("ocsp_foreign_signer");
    ASSERT_TRUE(foreign.has_value());
    const x509_verify_result foreign_result = empty_store.verify_ocsp_response_signature(*foreign, *issuer);
    EXPECT_EQ(foreign_result.error, x509_verify_error::bad_signature);
    EXPECT_FALSE(foreign_result);

    const optional<ocsp_response> delegated = load_vector_ocsp("ocsp_delegated_name");
    ASSERT_TRUE(delegated.has_value());
    const vector<x509_cert> certs = delegated->certificates();
    ASSERT_FALSE(certs.empty());
    x509_store responder_store;
    responder_store.add_ocsp_responder_certificate(certs[0]);
    const x509_verify_result responder_result = responder_store.verify_ocsp_response_signature(*delegated, *issuer);
    EXPECT_EQ(responder_result.error, x509_verify_error::ok);
    EXPECT_TRUE(responder_result);

    x509_store trust_store;
    trust_store.add_certificate(certs[0]);
    const x509_verify_result trusted_result = trust_store.verify_ocsp_response_signature(*delegated, *issuer);
    EXPECT_EQ(trusted_result.error, x509_verify_error::ok);

    const optional<x509_cert> other_issuer = veccrypto::load_cert("root_rsa");
    ASSERT_TRUE(other_issuer.has_value());
    const x509_verify_result trusted_fallback_result =
            trust_store.verify_ocsp_response_signature(*delegated, *other_issuer);
    EXPECT_EQ(trusted_fallback_result.error, x509_verify_error::ok);
}

TEST(X509StoreTest, HandlesOcspFailurePrecedenceAndUnsuccessfulResponses) {
    const optional<x509_cert> root = veccrypto::load_cert("root_rsa");
    const optional<x509_cert> intermediate = veccrypto::load_cert("inter_a");
    const optional<x509_cert> leaf = veccrypto::load_cert("leaf_ok");
    ASSERT_TRUE(root && intermediate && leaf);
    const vector<x509_cert> chain{*leaf, *intermediate};

    const optional<ocsp_response> try_later = load_vector_ocsp("ocsp_try_later");
    ASSERT_TRUE(try_later.has_value());
    EXPECT_EQ(verify_store_case(*root, chain, {}, {*try_later}, x509_revocation_mode::strict), x509_verify_error::ok);

    const optional<ocsp_response> foreign = load_vector_ocsp("ocsp_foreign_signer");
    const optional<ocsp_response> expired = load_vector_ocsp("ocsp_expired");
    const optional<ocsp_response> unknown = load_vector_ocsp("ocsp_unknown_sha256");
    ASSERT_TRUE(foreign && expired && unknown);
    EXPECT_EQ(verify_store_case(*root, chain, {}, {*foreign, *foreign}, x509_revocation_mode::strict),
              x509_verify_error::bad_signature);
    EXPECT_EQ(verify_store_case(*root, chain, {}, {*foreign, *expired, *unknown}, x509_revocation_mode::strict),
              x509_verify_error::bad_signature);
}

TEST(X509StoreTest, HandlesCrlFailurePrecedenceAndDeltaFallback) {
    const optional<x509_cert> root = veccrypto::load_cert("root_rsa");
    const optional<x509_cert> intermediate = veccrypto::load_cert("inter_a");
    const optional<x509_cert> leaf = veccrypto::load_cert("leaf_ok");
    ASSERT_TRUE(root && intermediate && leaf);
    const vector<x509_cert> chain{*leaf, *intermediate};

    const optional<crl> bad_signature = load_vector_crl("crl_bad_signature");
    const optional<crl> expired = load_vector_crl("crl_expired");
    const optional<crl> clean = load_vector_crl("crl_leaf_clean");
    const optional<crl> delta = load_vector_crl("crl_delta_indicator");
    ASSERT_TRUE(bad_signature && expired && clean && delta);
    EXPECT_EQ(verify_store_case(*root, chain, {*bad_signature, *expired}, {}, x509_revocation_mode::strict),
              x509_verify_error::bad_signature);
    EXPECT_EQ(verify_store_case(*root, chain, {*clean}, {}, x509_revocation_mode::strict), x509_verify_error::ok);
    EXPECT_EQ(verify_store_case(*root, chain, {*clean, *delta}, {}, x509_revocation_mode::strict),
              x509_verify_error::invalid_chain);
    EXPECT_EQ(verify_store_case(*root, chain, {*clean, *delta}, {}, x509_revocation_mode::best_effort),
              x509_verify_error::ok);
}

TEST(X509StoreTest, RequireRevocationModeNeedsLeafProof) {
    const optional<x509_cert> root = veccrypto::load_cert("root_rsa");
    const optional<x509_cert> intermediate = veccrypto::load_cert("inter_a");
    const optional<x509_cert> leaf = veccrypto::load_cert("leaf_ok");
    const optional<crl> clean = load_vector_crl("crl_leaf_clean");
    ASSERT_TRUE(root && intermediate && leaf && clean);
    const vector<x509_cert> chain{*leaf, *intermediate};

    EXPECT_EQ(verify_store_case(*root, chain, {}, {}, x509_revocation_mode::strict), x509_verify_error::ok);
    EXPECT_EQ(verify_store_case(*root, chain, {}, {}, x509_revocation_mode::require), x509_verify_error::invalid_chain);
    EXPECT_EQ(verify_store_case(*root, chain, {*clean}, {}, x509_revocation_mode::require), x509_verify_error::ok);
}

TEST(X509StoreTest, ZeroSerialIsAllowedOnlyForTrustAnchors) {
    const byte_vector bundle = read_file("tests/resource/cacert.pem");
    ASSERT_FALSE(bundle.empty());
    string_view cursor(reinterpret_cast<const char*>(bundle.data()), bundle.size());
    optional<x509_cert> zero_root;
    while (!cursor.empty()) {
        const optional<pem_block> block = pem_decode_next(cursor);
        if (!block) {
            break;
        }
        if (block->label != "CERTIFICATE") {
            continue;
        }
        const optional<x509_cert> parsed = x509_cert::parse(const_byte_view(block->der.data(), block->der.size()));
        if (parsed && parsed->serial_number() == "00" && parsed->is_self_signed()) {
            zero_root = *parsed;
            break;
        }
    }
    ASSERT_TRUE(zero_root.has_value());
    x509_store anchor_store;
    anchor_store.add_certificate(*zero_root);
    EXPECT_TRUE(anchor_store.verify_at(vector<x509_cert>{*zero_root}, string_view(), fixed_validation_time(), 8,
                                       x509_purpose::any));

    const optional<x509_cert> test_root =
            x509_cert::parse(store_certificate_with_subject(store_sequence({}), 0x01).view());
    ASSERT_TRUE(test_root.has_value());
    x509_store store;
    store.add_certificate(*test_root);
    const optional<x509_cert> zero_ee =
            x509_cert::parse(store_certificate_with_subject(store_sequence({}), 0x00).view());
    ASSERT_TRUE(zero_ee.has_value());
    EXPECT_EQ(store.verify_at(vector<x509_cert>{*zero_ee}, string_view(), fixed_validation_time(), 8, x509_purpose::any)
                      .error,
              x509_verify_error::invalid_chain);

    const byte_vector ca_extension =
            store_crl_extension(store_hex("551d13"), store_sequence({store_tlv(0x01, {0xFF})}), true);
    const optional<x509_cert> zero_ca =
            x509_cert::parse(store_certificate_with_subject(store_sequence({}), 0x00, {ca_extension}).view());
    ASSERT_TRUE(zero_ca.has_value());
    const optional<x509_cert> normal_leaf =
            x509_cert::parse(store_certificate_with_subject(store_sequence({}), 0x01).view());
    ASSERT_TRUE(normal_leaf.has_value());
    EXPECT_EQ(store.verify_at(vector<x509_cert>{*normal_leaf, *zero_ca}, string_view(), fixed_validation_time(), 8,
                              x509_purpose::any)
                      .error,
              x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, VerifiesChainBuildingEdgeCases) {
    const optional<x509_cert> root = read_fixture("root_nc2.crt");
    const optional<x509_cert> intermediate = read_fixture("nc_intermediate.crt");
    const optional<x509_cert> leaf = read_fixture("nc_chain_good.crt");
    const optional<x509_cert> other = read_fixture("root_nonca.crt");
    ASSERT_TRUE(root && intermediate && leaf && other);
    x509_store store;
    store.add_certificate(*root);
    EXPECT_EQ(store.verify(vector<x509_cert>{x509_cert()}, string_view()).error, x509_verify_error::invalid_chain);
    EXPECT_EQ(store.verify(vector<x509_cert>{*leaf, x509_cert()}, string_view("ok.example.com")).error,
              x509_verify_error::untrusted_root);
    EXPECT_EQ(store.verify(vector<x509_cert>{*leaf, *other}, string_view("ok.example.com")).error,
              x509_verify_error::untrusted_root);

    x509_store intermediate_store;
    intermediate_store.add_certificate(*intermediate);
    EXPECT_TRUE(intermediate_store.verify(vector<x509_cert>{*leaf}, string_view("ok.example.com")));
}

TEST(X509StoreTest, HandlesInvalidInputsDuplicateDistrustAndDefaultPathsWithoutStatistics) {
    x509_store store;
    store.add_certificate(x509_cert());
    EXPECT_EQ(store.size(), 0u);
    store.add_ocsp_responder_certificate(x509_cert());
    EXPECT_EQ(store.ocsp_responder_count(), 0u);
    const optional<x509_cert> first = read_fixture("root_nc2.crt");
    const optional<x509_cert> second = read_fixture("root_pathlen.crt");
    const optional<x509_cert> third = read_fixture("root_nonca.crt");
    ASSERT_TRUE(first && second && third);
    store.add_distrusted_certificate(*first);
    store.add_distrusted_certificate(*second);
    EXPECT_EQ(store.distrusted_count(), 2u);
    EXPECT_TRUE(store.is_distrusted(*first));
    EXPECT_TRUE(store.is_distrusted(*second));
    EXPECT_FALSE(store.is_distrusted(*third));
    static_cast<void>(store.load_default_paths(nullptr));
}

TEST(X509StoreTest, SyntheticIndirectCrlRejectsUnknownCriticalAndUnverifiedSigners) {
    const optional<x509_cert> root = read_fixture("revocation_root.crt");
    const optional<x509_cert> leaf = read_fixture("revocation_leaf_direct_revoked.crt");
    if (!root || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const byte_vector serial = store_serial_bytes_of(*leaf);
    ASSERT_FALSE(serial.empty());
    const byte_vector issuer = store_indirect_issuer_root();
    const vector<x509_cert> chain{*leaf};

    const byte_vector unknown_critical = store_crl_extension(store_hex("551d63"), store_tlv(0x05, {}), true);
    const optional<crl> with_unknown =
            crl::parse(store_crl_der(issuer, serial, {store_idp_indirect_extension(), unknown_critical},
                                     "261130221904Z", "361127221904Z")
                               .view());
    ASSERT_TRUE(with_unknown.has_value());
    x509_store unknown_store;
    unknown_store.add_certificate(*root);
    unknown_store.add_crl(*with_unknown);
    unknown_store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(unknown_store.verify(chain, string_view(), 8, x509_purpose::any).error, x509_verify_error::invalid_chain);

    const byte_vector empty_subject = store_sequence({});
    const optional<x509_cert> empty_name = x509_cert::parse(store_certificate_with_subject(empty_subject, 0x05).view());
    ASSERT_TRUE(empty_name.has_value());
    const optional<x509_cert> exact_name = x509_cert::parse(store_certificate_with_subject(issuer, 0x06).view());
    ASSERT_TRUE(exact_name.has_value());
    const byte_vector same_length_issuer = store_sequence(
            {store_rdn(store_hex("550403"), "NeForce Revocation Root CB"), store_rdn(store_hex("55040a"), "NeForce")});
    const optional<x509_cert> same_length_name =
            x509_cert::parse(store_certificate_with_subject(same_length_issuer, 0x07).view());
    ASSERT_TRUE(same_length_name.has_value());
    const byte_vector short_issuer = store_sequence({store_rdn(store_hex("550403"), "NeForce Root")});
    const optional<x509_cert> short_name = x509_cert::parse(store_certificate_with_subject(short_issuer, 0x08).view());
    ASSERT_TRUE(short_name.has_value());

    const optional<crl> unverified = crl::parse(
            store_crl_der(issuer, serial, {store_idp_indirect_extension()}, "261130221904Z", "361127221904Z").view());
    ASSERT_TRUE(unverified.has_value());
    x509_store unverified_store;
    unverified_store.add_certificate(*root);
    unverified_store.add_certificate(*exact_name);
    unverified_store.add_certificate(*same_length_name);
    unverified_store.add_certificate(*short_name);
    unverified_store.add_certificate(*empty_name);
    unverified_store.add_crl(*unverified);
    unverified_store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(unverified_store.verify(chain, string_view(), 8, x509_purpose::any).error,
              x509_verify_error::bad_signature);
}

TEST(X509StoreTest, FiltersIndirectCrlForNonRevokedCertificate) {
    const optional<x509_cert> root = read_fixture("revocation_root.crt");
    const optional<x509_cert> leaf = read_fixture("revocation_leaf_direct.crt");
    if (!root || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const byte_vector other_serial = {0x7F, 0x01};
    const optional<crl> unrelated =
            crl::parse(store_crl_der(store_indirect_issuer_root(), other_serial, {store_idp_indirect_extension()},
                                     "261130221904Z", "361127221904Z")
                               .view());
    ASSERT_TRUE(unrelated.has_value());
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*unrelated);
    store.set_revocation_mode(x509_revocation_mode::strict);
    const vector<x509_cert> chain{*leaf};
    EXPECT_EQ(store.verify(chain, string_view(), 8, x509_purpose::any).error, x509_verify_error::bad_signature);
}

TEST(X509StoreTest, HandlesMultipleCrlsAndDuplicateDeltaEntries) {
    const optional<x509_cert> root = veccrypto::load_cert("root_rsa");
    const optional<x509_cert> intermediate = veccrypto::load_cert("inter_a");
    const optional<x509_cert> leaf = veccrypto::load_cert("leaf_ok");
    ASSERT_TRUE(root && intermediate && leaf);
    const vector<x509_cert> chain{*leaf, *intermediate};
    const optional<crl> clean = load_vector_crl("crl_leaf_clean");
    const optional<crl> delta = load_vector_crl("crl_delta_indicator");
    ASSERT_TRUE(clean && delta);
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*clean);
    store.add_crl(*clean);
    store.add_crl(*clean);
    store.add_crl(*clean);
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(store.verify(chain, string_view(), 8, x509_purpose::any).error, x509_verify_error::ok);

    x509_store delta_store;
    delta_store.add_certificate(*root);
    delta_store.add_crl(*clean);
    delta_store.add_crl(*delta);
    delta_store.add_crl(*delta);
    delta_store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(delta_store.verify(chain, string_view(), 8, x509_purpose::any).error, x509_verify_error::invalid_chain);
}


TEST(X509StoreTest, HandlesHostnameLexingBoundaries) {
    const optional<x509_cert> anchor = read_fixture("root_nonca.crt");
    const optional<x509_cert> good = read_fixture("wc_good_nonca.crt");
    const optional<x509_cert> ipv6 = read_fixture("ipv6_leaf.crt");
    const optional<x509_cert> ipv4 = read_fixture("ipv4_leaf.crt");
    if (!anchor || !good || !ipv6 || !ipv4) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*anchor);
    EXPECT_EQ(verify_one(store, *good, string_view(".")).error, x509_verify_error::hostname_mismatch);
    EXPECT_TRUE(verify_one(store, *ipv6, string_view("2001:DB8::1")));
    EXPECT_EQ(verify_one(store, *ipv6, string_view("2001:db8::1.2.3.4")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *ipv4, string_view("::ffff:192.168.0.1")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *good, string_view("a:g")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *good, string_view("a:.")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *good, string_view("-1.2.3.4")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *good, string_view("1.2.3.x")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *good, string_view("a.b.example.com")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *good, string_view("example.com")).error, x509_verify_error::hostname_mismatch);
    EXPECT_EQ(verify_one(store, *good, string_view("a.example.org")).error, x509_verify_error::hostname_mismatch);
}


TEST(X509StoreTest, HandlesManyTrustedCandidatesAndDistrustCapacity) {
    const optional<x509_cert> root = veccrypto::load_cert("root_rsa");
    const optional<x509_cert> intermediate = veccrypto::load_cert("inter_a");
    const optional<x509_cert> leaf = veccrypto::load_cert("leaf_ok");
    ASSERT_TRUE(root && intermediate && leaf);
    const byte_vector duplicate_subject = store_sequence({store_rdn(store_hex("550403"), "NeForce Intermediate CA")});
    x509_store store;
    for (byte_t serial = 0x0A; serial < 0x0E; ++serial) {
        const optional<x509_cert> synthetic =
                x509_cert::parse(store_certificate_with_subject(duplicate_subject, serial).view());
        ASSERT_TRUE(synthetic.has_value());
        store.add_certificate(*synthetic);
    }
    store.add_certificate(*intermediate);
    store.add_certificate(*root);
    const vector<x509_cert> chain{*leaf};
    EXPECT_TRUE(store.verify(chain, string_view("www.example.com"), 8, x509_purpose::server_auth));

    x509_store distrust_store;
    const char* distrust_names[] = {"root_rsa", "root_ec", "inter_a", "leaf_ip", "leaf_ok", "leaf_wildcard"};
    for (const char* name: distrust_names) {
        const optional<x509_cert> certificate = veccrypto::load_cert(name);
        ASSERT_TRUE(certificate.has_value()) << name;
        distrust_store.add_distrusted_certificate(*certificate);
    }
    EXPECT_EQ(distrust_store.distrusted_count(), 6u);

    const optional<crl> clean = load_vector_crl("crl_leaf_clean");
    const optional<crl> delta = load_vector_crl("crl_delta_indicator");
    ASSERT_TRUE(clean && delta);
    x509_store delta_store;
    delta_store.add_certificate(*root);
    delta_store.add_crl(*clean);
    for (size_t i = 0; i < 6; ++i) {
        delta_store.add_crl(*delta);
    }
    delta_store.set_revocation_mode(x509_revocation_mode::strict);
    const vector<x509_cert> chain_with_intermediate{*leaf, *intermediate};
    EXPECT_EQ(delta_store.verify(chain_with_intermediate, string_view(), 8, x509_purpose::any).error,
              x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, RejectsInvalidWildcardSanPatterns) {
    auto verify_pattern = [](const string_view pattern, const string_view host, const bool expected_ok) {
        const byte_vector san = store_sequence({store_tlv(0x82, store_ascii(pattern))});
        const byte_vector der = store_certificate_with_subject(store_sequence({}), 0x02,
                                                               {store_crl_extension(store_hex("551d11"), san, false)});
        const optional<x509_cert> certificate = x509_cert::parse(der.view());
        ASSERT_TRUE(certificate.has_value());
        x509_store store;
        store.add_certificate(*certificate);
        const vector<x509_cert> chain{*certificate};
        const x509_verify_result result = store.verify(chain, host);
        if (expected_ok) {
            EXPECT_TRUE(result);
        } else {
            EXPECT_EQ(result.error, x509_verify_error::hostname_mismatch);
        }
    };
    verify_pattern("a*.example.com", "a.example.com", false);
    verify_pattern("*", "a", false);
    verify_pattern("*x.example.com", "a.example.com", false);
    verify_pattern("*.com", "a.com", false);
    verify_pattern("*.example.com", "a.example.com", true);
    verify_pattern("*.example.com", "b.a.example.com", false);
}

TEST(X509StoreTest, MatchesCrlDistributionPointExtensionAccessors) {
    const byte_vector uri = store_ascii("http://crl.example.com/a.crl");
    const byte_vector full_name = store_tlv(0xA0, store_tlv(0x86, uri));
    const byte_vector distribution_point = store_tlv(0xA0, full_name);
    const byte_vector cert_dp = store_sequence({store_sequence({distribution_point})});
    const byte_vector idp_value = store_sequence({distribution_point});
    const byte_vector idp_extension = store_crl_extension(store_hex("551d1c"), idp_value, true);
    const byte_vector issuer = store_sequence({store_rdn(store_hex("550403"), "CRL Issuer")});
    const optional<crl> idp =
            crl::parse(store_crl_der(issuer, {0x01}, {idp_extension}, "261130221904Z", "361127221904Z").view());
    ASSERT_TRUE(idp.has_value());

    const auto cert_with_extensions = [](const vector<byte_vector>& extensions) {
        return x509_cert::parse(store_certificate_with_subject(store_sequence({}), 0x02, extensions).view());
    };
    const optional<x509_cert> matching =
            cert_with_extensions({store_crl_extension(store_hex("551d1f"), cert_dp, false)});
    ASSERT_TRUE(matching.has_value());
    EXPECT_TRUE(idp->applies_to(*matching));

    const byte_vector other_uri = store_ascii("http://crl.example.com/other.crl");
    const byte_vector other_dp =
            store_sequence({store_sequence({store_tlv(0xA0, store_tlv(0xA0, store_tlv(0x86, other_uri)))})});
    const optional<x509_cert> other = cert_with_extensions({store_crl_extension(store_hex("551d1f"), other_dp, false)});
    ASSERT_TRUE(other.has_value());
    EXPECT_FALSE(idp->applies_to(*other));

    const optional<x509_cert> missing_extension = cert_with_extensions({});
    ASSERT_TRUE(missing_extension.has_value());
    EXPECT_FALSE(idp->applies_to(*missing_extension));

    const byte_vector missing_name = store_sequence({store_sequence({})});
    const optional<x509_cert> missing_name_cert =
            cert_with_extensions({store_crl_extension(store_hex("551d1f"), missing_name, false)});
    ASSERT_TRUE(missing_name_cert.has_value());
    EXPECT_FALSE(idp->applies_to(*missing_name_cert));

    const optional<x509_cert> duplicate_extension =
            cert_with_extensions({store_crl_extension(store_hex("551d1f"), cert_dp, false),
                                  store_crl_extension(store_hex("551d1f"), cert_dp, false)});
    ASSERT_TRUE(duplicate_extension.has_value());
    EXPECT_FALSE(idp->applies_to(*duplicate_extension));

    const byte_vector relative_value = store_sequence({store_sequence({store_tlv(0xA0, store_tlv(0xA1, {}))})});
    const optional<x509_cert> relative =
            cert_with_extensions({store_crl_extension(store_hex("551d1f"), relative_value, false)});
    ASSERT_TRUE(relative.has_value());
    EXPECT_FALSE(idp->applies_to(*relative));

    const byte_vector unsupported_value = store_sequence(
            {store_sequence({store_tlv(0xA0, store_tlv(0xA0, store_tlv(0x82, store_ascii("example.com"))))})});
    const optional<x509_cert> unsupported =
            cert_with_extensions({store_crl_extension(store_hex("551d1f"), unsupported_value, false)});
    ASSERT_TRUE(unsupported.has_value());
    EXPECT_FALSE(idp->applies_to(*unsupported));
}

TEST(X509StoreTest, MissingFilesAndIncompletePemHeadersFailCleanly) {
    x509_store store;
    EXPECT_FALSE(store.load_file(coverage_temp_path("missing-cert.pem")));
    EXPECT_FALSE(store.load_crl_file(coverage_temp_path("missing-crl.pem")));
    EXPECT_FALSE(store.load_ocsp_response_file(coverage_temp_path("missing-ocsp.pem")));
    EXPECT_EQ(store.size(), 0u);
    EXPECT_EQ(store.crl_count(), 0u);
    EXPECT_EQ(store.ocsp_response_count(), 0u);

    const path cert_file = coverage_temp_path("incomplete-cert.pem");
    const path crl_file = coverage_temp_path("incomplete-crl.pem");
    const path ocsp_file = coverage_temp_path("incomplete-ocsp.pem");
    ASSERT_TRUE(filesystem::create_and_write(cert_file, string("-----BEGIN CERTIFICATE-----\n")));
    ASSERT_TRUE(filesystem::create_and_write(crl_file, string("-----BEGIN X509 CRL-----\n")));
    ASSERT_TRUE(filesystem::create_and_write(ocsp_file, string("-----BEGIN OCSP RESPONSE-----\n")));
    EXPECT_FALSE(store.load_file(cert_file));
    EXPECT_FALSE(store.load_crl_file(crl_file));
    EXPECT_FALSE(store.load_ocsp_response_file(ocsp_file));
    EXPECT_EQ(store.size(), 0u);
    EXPECT_EQ(store.crl_count(), 0u);
    EXPECT_EQ(store.ocsp_response_count(), 0u);
    static_cast<void>(filesystem::remove(cert_file));
    static_cast<void>(filesystem::remove(crl_file));
    static_cast<void>(filesystem::remove(ocsp_file));
}

TEST(X509StoreTest, HandlesHostnameViewsWithAdjacentCharactersOutsideTheView) {
    const byte_vector san = store_sequence({store_tlv(0x82, store_ascii("abc"))});
    const byte_vector der = store_certificate_with_subject(store_sequence({}), 0x02,
                                                           {store_crl_extension(store_hex("551d11"), san, false)});
    const optional<x509_cert> certificate = x509_cert::parse(der.view());
    ASSERT_TRUE(certificate.has_value());
    x509_store store;
    store.add_certificate(*certificate);
    string backing("abc:def");
    const string_view hostname(backing.data(), 3);
    const vector<x509_cert> chain{*certificate};
    EXPECT_TRUE(store.verify(chain, hostname));
}

TEST(X509StoreTest, AllowsChainAtMaxDepthBoundary) {
    const optional<x509_cert> root = veccrypto::load_cert("root_rsa");
    const optional<x509_cert> intermediate = veccrypto::load_cert("inter_a");
    const optional<x509_cert> leaf = veccrypto::load_cert("leaf_ok");
    ASSERT_TRUE(root && intermediate && leaf);
    x509_store store;
    store.add_certificate(*root);
    const vector<x509_cert> chain{*leaf, *intermediate};
    EXPECT_EQ(store.verify(chain, string_view(), 1, x509_purpose::any).error, x509_verify_error::ok);
}

TEST(X509StoreTest, PrefersOnlyStrictlyHigherNumberedDeltaCrl) {
    const optional<x509_cert> root = read_fixture("ecc-dtls/ca.crt");
    const optional<x509_cert> leaf = read_fixture("ecc-dtls/client-rsa.crt");
    if (!root || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const byte_vector base_der =
            store_hex("3081e0308187020101300a06082a8648ce3d040302301f311d301b06035504030c144e65466f7263652044544c"
                      "532054657374204341170d3236313232353136333835335a170d3336313232323136333835335a3027302502"
                      "141858f14513df65f356987e1951893958037a496d170d3236313232353136333835305aa00e300c300a0603"
                      "551d140403020164300a06082a8648ce3d040302034800304502210095d010ee67bacb24f5e5e39715c6d195"
                      "ebe5c44e391d3f9c8ffcaad9c930216702203403bf06acab355c002347134d9cec019b819a653b4bcee5dc9e"
                      "e828afc6a799");
    const byte_vector delta1_der =
            store_hex("3081fe3081a5020101300a06082a8648ce3d040302301f311d301b06035504030c144e65466f726365204454"
                      "4c532054657374204341170d3236313232353136333930335a170d3336313232323136333930335a30353033"
                      "02141858f14513df65f356987e1951893958037a496d170d3236313232353136333835365a300c300a060355"
                      "1d1504030a0108a01e301c300d0603551d1b0101ff0403020164300b0603551d140404020200c8300a06082a"
                      "8648ce3d0403020348003045022100fa31a3ec85ddfacb013057d3ba37804c78c817536a29c968fb257c6e36"
                      "67814f022067bb92ba3e4599fc9e4558f2698591282f413255c5e66e8b91fae023620dc3c3");
    const byte_vector delta2_der =
            store_hex("3081c6306e020101300a06082a8648ce3d040302301f311d301b06035504030c144e65466f7263652044544c"
                      "532054657374204341170d3236313232353136333930355a170d3336313232323136333930355aa01e301c30"
                      "0d0603551d1b0101ff0403020164300b0603551d140404020200c8300a06082a8648ce3d0403020348003045"
                      "022100bbabfcf201645ad58c5f4e40d2d91ba73e5f7e58f7d330797dbdb8f753fab41a022011458ff377201"
                      "e8e42147d825087ad19a2d05bcfde669fa4d2f19adff1bb355c");
    const optional<crl> base = crl::parse(base_der.view());
    const optional<crl> delta_one = crl::parse(delta1_der.view());
    const optional<crl> delta_two = crl::parse(delta2_der.view());
    ASSERT_TRUE(base && delta_one && delta_two);
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*base);
    store.add_crl(*delta_one);
    store.add_crl(*delta_two);
    store.set_revocation_mode(x509_revocation_mode::strict);
    const vector<x509_cert> chain{*leaf};
    EXPECT_EQ(store.verify(chain, string_view(), 8, x509_purpose::any).error, x509_verify_error::ok);
}
