#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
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
