#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    optional<x509_cert> fixture_cert(const string_view name) {
        const optional<byte_vector> data = fixture_bytes(name);
        if (!data) {
            return none;
        }
        return x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(data->data()), data->size()));
    }

    optional<crl> fixture_crl(const string_view name) {
        const optional<byte_vector> data = fixture_bytes(name);
        if (!data) {
            return none;
        }
        return crl::parse_pem(string_view(reinterpret_cast<const char*>(data->data()), data->size()));
    }

    optional<crl> fixture_crl_der(const string_view name) {
        const optional<byte_vector> data = fixture_bytes(name);
        if (!data) {
            return none;
        }
        return crl::parse(const_byte_view(data->data(), data->size()));
    }

    vector<x509_cert> single(const x509_cert& certificate) { return vector<x509_cert>{certificate}; }

    byte_vector crl_tlv(const byte_t tag, const byte_vector& content) {
        byte_vector out;
        out.push_back(tag);
        if (content.size() < 0x80) {
            out.push_back(static_cast<byte_t>(content.size()));
        } else {
            out.push_back(static_cast<byte_t>(0x81));
            out.push_back(static_cast<byte_t>(content.size()));
        }
        for (const byte_t value: content) {
            out.push_back(value);
        }
        return out;
    }

    byte_vector crl_concat(const vector<byte_vector>& parts) {
        byte_vector out;
        for (const byte_vector& part: parts) {
            for (const byte_t value: part) {
                out.push_back(value);
            }
        }
        return out;
    }

    byte_vector crl_seq(const vector<byte_vector>& parts) { return crl_tlv(0x30, crl_concat(parts)); }

    byte_vector crl_ascii(const string_view text) {
        byte_vector out;
        for (size_t i = 0; i < text.size(); ++i) {
            out.push_back(static_cast<byte_t>(text[i]));
        }
        return out;
    }

    byte_vector crl_algorithm() { return crl_seq({from_hex("06092a864886f70d01010b").value(), crl_tlv(0x05, {})}); }

    byte_vector crl_extension_tlv(const byte_vector& oid, const byte_vector& value, const bool critical) {
        vector<byte_vector> parts;
        parts.push_back(crl_tlv(0x06, oid));
        if (critical) {
            parts.push_back(crl_tlv(0x01, {0xFF}));
        }
        parts.push_back(crl_tlv(0x04, value));
        return crl_seq(parts);
    }

    byte_vector crl_wrap(const byte_vector& tbs) {
        const byte_vector algorithm = crl_algorithm();
        return crl_seq({tbs, algorithm, crl_tlv(0x03, {0x00, 0x01, 0x02})});
    }

    const byte_vector& crl_issuer() {
        static const byte_vector value = crl_seq({});
        return value;
    }

    const byte_vector& crl_this_update() {
        static const byte_vector value = crl_tlv(0x17, crl_ascii("261130221904Z"));
        return value;
    }

    byte_vector certificate_with_crl_dp_extensions(const vector<byte_vector>& extensions) {
        const byte_vector algorithm = crl_algorithm();
        vector<byte_vector> tbs_parts;
        tbs_parts.push_back(crl_tlv(0xA0, crl_tlv(0x02, {0x02})));
        tbs_parts.push_back(crl_tlv(0x02, {0x01}));
        tbs_parts.push_back(algorithm);
        tbs_parts.push_back(crl_issuer());
        tbs_parts.push_back(
                crl_seq({crl_tlv(0x17, crl_ascii("261130221904Z")), crl_tlv(0x17, crl_ascii("361127221904Z"))}));
        tbs_parts.push_back(crl_issuer());
        tbs_parts.push_back(crl_seq({}));
        if (!extensions.empty()) {
            byte_vector encoded;
            for (const byte_vector& extension: extensions) {
                for (const byte_t value: extension) {
                    encoded.push_back(value);
                }
            }
            tbs_parts.push_back(crl_tlv(0xA3, crl_seq({encoded})));
        }
        return crl_seq({crl_seq(tbs_parts), algorithm, crl_tlv(0x03, {0x00, 0x01, 0x02})});
    }

    optional<x509_cert> parse_crl_dp_certificate(const vector<byte_vector>& extensions) {
        const byte_vector der = certificate_with_crl_dp_extensions(extensions);
        return x509_cert::parse(const_byte_view(der.data(), der.size()));
    }

    const byte_vector& crl_dp_extension_oid() {
        static const byte_vector value = from_hex("551d1f").value();
        return value;
    }

    const byte_vector& crl_idp_extension_oid() {
        static const byte_vector value = from_hex("551d1c").value();
        return value;
    }

    byte_vector crl_full_name(const string_view uri) { return crl_tlv(0xA0, crl_tlv(0x86, crl_ascii(uri))); }

    byte_vector crl_dp_extension_value(const string_view uri) {
        return crl_seq({crl_seq({crl_tlv(0xA0, crl_full_name(uri))})});
    }

    byte_vector crl_idp_extension_value(const string_view uri) { return crl_seq({crl_tlv(0xA0, crl_full_name(uri))}); }

    byte_vector crl_with_idp_extension_value(const byte_vector& idp_value) {
        const byte_vector v2 = crl_tlv(0x02, {0x01});
        const byte_vector extensions =
                crl_tlv(0xA0, crl_seq({crl_extension_tlv(crl_idp_extension_oid(), idp_value, true)}));
        return crl_wrap(crl_seq({v2, crl_algorithm(), crl_issuer(), crl_this_update(), extensions}));
    }

    byte_vector crl_directory_name(const string_view common_name) {
        const byte_vector attribute =
                crl_seq({crl_tlv(0x06, from_hex("550403").value()), crl_tlv(0x0C, crl_ascii(common_name))});
        return crl_seq({crl_tlv(0x31, attribute)});
    }
} // namespace


TEST(CRLTest, ParsesRsaSha256CertificateList) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<crl> list = fixture_crl("revocation_root.crl");
    if (!root || !list) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(list->is_valid());
    EXPECT_EQ(list->version(), 2u);
    EXPECT_EQ(list->issuer_name(), root->subject().to_string());
    EXPECT_FALSE(list->issuer_name().empty());
    EXPECT_GT(list->issuer_der().size(), 0u);
    EXPECT_TRUE(list->issued_by(*root));
    EXPECT_FALSE(list->is_revoked("3003"));
    EXPECT_TRUE(list->is_revoked("2001"));
    EXPECT_TRUE(list->is_revoked("002001"));
    EXPECT_FALSE(list->is_revoked("xyz"));
    EXPECT_FALSE(list->is_revoked(""));
    EXPECT_EQ(list->revoked_count(), 2u);
    EXPECT_TRUE(list->has_next_update());
    EXPECT_LE(list->this_update(), list->next_update());
    EXPECT_TRUE(list->is_time_valid(system_clock::now()));
    EXPECT_TRUE(list->verify_signature(*root));
    EXPECT_FALSE(list->has_unknown_critical_extension());

    bool reason_seen = false;
    for (const crl_revoked_certificate& entry: list->revoked_certificates()) {
        if (entry.serial_number != "3004") {
            continue;
        }
        for (const crl_extension& extension: entry.extensions) {
            if (extension.oid == "2.5.29.21") {
                reason_seen = true;
                EXPECT_FALSE(extension.value.empty());
            }
        }
    }
    EXPECT_TRUE(reason_seen);

    bool crl_number_seen = false;
    for (const crl_extension& extension: list->extensions()) {
        if (extension.oid == "2.5.29.20") {
            crl_number_seen = true;
        }
    }
    EXPECT_TRUE(crl_number_seen);
}

TEST(CRLTest, RoundTripsDerAndPemEncoding) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<crl> list = fixture_crl("revocation_root.crl");
    if (!root || !list) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const optional<crl> reparsed = crl::parse(list->raw());
    ASSERT_TRUE(reparsed.has_value());
    EXPECT_EQ(reparsed->version(), list->version());
    EXPECT_EQ(reparsed->issuer_name(), list->issuer_name());
    EXPECT_EQ(reparsed->revoked_count(), list->revoked_count());
    EXPECT_TRUE(reparsed->verify_signature(*root));

    const string pem = pem_encode("X509 CRL", list->raw());
    const optional<crl> from_pem = crl::parse_pem(pem.view());
    ASSERT_TRUE(from_pem.has_value());
    EXPECT_TRUE(from_pem->verify_signature(*root));

    const optional<crl> empty = crl::parse_pem(string_view());
    EXPECT_FALSE(empty.has_value());
    EXPECT_FALSE(crl().is_valid());
}

TEST(CRLTest, VerifiesSupportedSignatureAlgorithms) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> ec_root = fixture_cert("revocation_ec_root.crt");
    const optional<x509_cert> ed_root = fixture_cert("revocation_ed25519_root.crt");
    const optional<crl> pss = fixture_crl("revocation_root_pss.crl");
    const optional<crl> ec = fixture_crl("revocation_ec.crl");
    const optional<crl> ed = fixture_crl("revocation_ed25519.crl");
    if (!root || !ec_root || !ed_root || !pss || !ec || !ed) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(pss->verify_signature(*root));
    EXPECT_FALSE(pss->verify_signature(*ec_root));

    EXPECT_TRUE(ec->verify_signature(*ec_root));
    EXPECT_FALSE(ec->verify_signature(*root));
    EXPECT_TRUE(ec->is_revoked("4001"));

    EXPECT_TRUE(ed->verify_signature(*ed_root));
    EXPECT_FALSE(ed->verify_signature(*root));
    EXPECT_TRUE(ed->is_revoked("5001"));
}

TEST(CRLTest, RejectsUndecodableEntryExtension) {
    const optional<byte_vector> original = fixture_bytes("revocation_idp_indirect.crl");
    const optional<byte_vector> malformed = fixture_bytes("crl_bad_entry_extension.der");
    ASSERT_TRUE(original.has_value());
    ASSERT_TRUE(malformed.has_value());
    EXPECT_TRUE(crl::parse(original->view()).has_value());
    // A revoked entry whose certificateIssuer extension cannot be decoded must invalidate the
    // whole CRL instead of being skipped (RFC 5280 section 5.3 critical-entry gate).
    EXPECT_FALSE(crl::parse(malformed->view()).has_value());
}

TEST(CRLTest, RejectsMalformedEncoding) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<crl> list = fixture_crl("revocation_root.crl");
    if (!root || !list) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const byte_vector der = list->der();
    byte_vector trailing = der;
    trailing.push_back(0x00);
    EXPECT_FALSE(crl::parse(const_byte_view(trailing.data(), trailing.size())).has_value());
    EXPECT_FALSE(crl::parse(const_byte_view(der.data(), der.size() - 1)).has_value());
    EXPECT_FALSE(crl::parse(const_byte_view()).has_value());
    EXPECT_FALSE(crl::parse(const_byte_view(der.data(), 0)).has_value());

    const optional<x509_cert> certificate = fixture_cert("revocation_root.crt");
    ASSERT_TRUE(certificate.has_value());
    EXPECT_FALSE(crl::parse(certificate->raw()).has_value());
}

TEST(CRLTest, RejectsTamperedSignature) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<crl> tampered = fixture_crl("revocation_root_badsig.crl");
    if (!root || !tampered) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(tampered->is_valid());
    EXPECT_FALSE(tampered->verify_signature(*root));
    EXPECT_TRUE(tampered->is_revoked("3004"));
}

TEST(CRLTest, ReportsTimeValidity) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<crl> expired = fixture_crl("revocation_root_expired.crl");
    if (!root || !expired) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(expired->has_next_update());
    EXPECT_FALSE(expired->is_time_valid(system_clock::now()));
    EXPECT_TRUE(expired->is_time_valid(expired->this_update()));
    EXPECT_TRUE(expired->verify_signature(*root));
}

TEST(CRLTest, StoreRejectsCertificateRevokedByCrl) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<crl> list = fixture_crl("revocation_root.crl");
    const optional<x509_cert> revoked_leaf = fixture_cert("revocation_leaf_direct_revoked.crt");
    const optional<x509_cert> good_leaf = fixture_cert("revocation_leaf_direct.crt");
    if (!root || !list || !revoked_leaf || !good_leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*list);
    EXPECT_EQ(store.crl_count(), 1u);
    EXPECT_EQ(store.verify(single(*revoked_leaf), string_view("direct-revoked.revocation.test")).error,
              x509_verify_error::revoked);
    EXPECT_TRUE(store.verify(single(*good_leaf), string_view("direct.revocation.test")));
}

TEST(CRLTest, StoreRejectsIntermediateRevokedByRootCrl) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<crl> list = fixture_crl("revocation_root.crl");
    const optional<x509_cert> intermediate = fixture_cert("revocation_intermediate_revoked.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_under_revoked.crt");
    if (!root || !list || !intermediate || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*list);
    const vector<x509_cert> chain{*leaf, *intermediate};
    EXPECT_EQ(store.verify(chain, string_view("under-revoked.revocation.test")).error, x509_verify_error::revoked);
}

TEST(CRLTest, StoreRejectsLeafRevokedByIntermediateCrl) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> intermediate = fixture_cert("revocation_intermediate.crt");
    const optional<crl> list = fixture_crl("revocation_intermediate.crl");
    const optional<x509_cert> revoked_leaf = fixture_cert("revocation_leaf_revoked.crt");
    if (!root || !intermediate || !list || !revoked_leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*list);
    const vector<x509_cert> chain{*revoked_leaf, *intermediate};
    EXPECT_EQ(store.verify(chain, string_view("revoked.revocation.test")).error, x509_verify_error::revoked);
}

TEST(CRLTest, StoreAppliesConfiguredRevocationMode) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_direct.crt");
    const optional<crl> expired = fixture_crl("revocation_root_expired.crl");
    const optional<crl> tampered = fixture_crl("revocation_root_badsig.crl");
    if (!root || !leaf || !expired || !tampered) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*expired);
    EXPECT_EQ(store.revocation_mode(), x509_revocation_mode::best_effort);
    EXPECT_TRUE(store.verify(single(*leaf), string_view()));
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(store.verify(single(*leaf), string_view()).error, x509_verify_error::expired);

    x509_store tampered_store;
    tampered_store.add_certificate(*root);
    tampered_store.add_crl(*tampered);
    tampered_store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(tampered_store.verify(single(*leaf), string_view()).error, x509_verify_error::bad_signature);
}

TEST(CRLTest, StoreIgnoresCrlFromAnotherIssuer) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_direct.crt");
    const optional<crl> foreign = fixture_crl("revocation_ec.crl");
    if (!root || !leaf || !foreign) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*foreign);
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_TRUE(store.verify(single(*leaf), string_view("direct.revocation.test")));
}

TEST(CRLTest, StoreIgnoresInvalidCrlHandle) {
    x509_store store;
    store.add_crl(crl());
    EXPECT_EQ(store.crl_count(), 0u);
}

TEST(CRLTest, ParsesDeltaCrlMetadata) {
    const optional<crl> base = fixture_crl_der("revocation_delta_base.crl");
    const optional<crl> delta = fixture_crl_der("revocation_delta.crl");
    const optional<crl> bad_base = fixture_crl_der("revocation_delta_bad_base.crl");
    if (!base || !delta || !bad_base) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_FALSE(base->is_delta());
    EXPECT_TRUE(base->crl_number().has_value());
    EXPECT_EQ(*base->crl_number(), 7000u);
    EXPECT_FALSE(base->base_crl_number().has_value());

    EXPECT_TRUE(delta->is_delta());
    ASSERT_TRUE(delta->crl_number().has_value());
    ASSERT_TRUE(delta->base_crl_number().has_value());
    EXPECT_EQ(*delta->crl_number(), 7001u);
    EXPECT_EQ(*delta->base_crl_number(), 7000u);
    EXPECT_TRUE(delta->is_delta_compatible(*base));
    EXPECT_FALSE(base->is_delta_compatible(*delta));
    EXPECT_FALSE(bad_base->is_delta_compatible(*base));
    EXPECT_FALSE(delta->is_delta_compatible(*bad_base));

    bool removed = false;
    bool superseded = false;
    for (const crl_revoked_certificate& entry: delta->revoked_certificates()) {
        if (entry.serial_number == "3004") {
            removed = entry.has_reason && entry.reason == 8;
        }
        if (entry.serial_number == "3003") {
            superseded = entry.has_reason && entry.reason == 4;
        }
    }
    EXPECT_TRUE(removed);
    EXPECT_TRUE(superseded);
}

TEST(CRLTest, MergesBaseAndDelta) {
    const optional<crl> base = fixture_crl_der("revocation_delta_base.crl");
    const optional<crl> delta = fixture_crl_der("revocation_delta.crl");
    const optional<x509_cert> direct = fixture_cert("revocation_leaf_direct.crt");
    const optional<x509_cert> direct_revoked = fixture_cert("revocation_leaf_direct_revoked.crt");
    const optional<x509_cert> leaf_good = fixture_cert("revocation_leaf_good.crt");
    if (!base || !delta || !direct || !direct_revoked || !leaf_good) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(base->is_revoked(*direct_revoked));
    EXPECT_FALSE(base->is_revoked(*direct));

    const optional<bool> removed = base->is_revoked_with_delta(*direct_revoked, *delta);
    ASSERT_TRUE(removed.has_value());
    EXPECT_FALSE(*removed);

    const optional<bool> added = base->is_revoked_with_delta(*direct, *delta);
    ASSERT_TRUE(added.has_value());
    EXPECT_TRUE(*added);

    const optional<bool> untouched = base->is_revoked_with_delta(*leaf_good, *delta);
    ASSERT_TRUE(untouched.has_value());
    EXPECT_FALSE(*untouched);

    EXPECT_FALSE(delta->is_revoked_with_delta(*direct, *base).has_value());
}

TEST(CRLTest, StoreAppliesDeltaCrl) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<crl> base = fixture_crl_der("revocation_delta_base.crl");
    const optional<crl> delta = fixture_crl_der("revocation_delta.crl");
    const optional<crl> bad_base = fixture_crl_der("revocation_delta_bad_base.crl");
    const optional<x509_cert> direct = fixture_cert("revocation_leaf_direct.crt");
    const optional<x509_cert> direct_revoked = fixture_cert("revocation_leaf_direct_revoked.crt");
    if (!root || !base || !delta || !bad_base || !direct || !direct_revoked) {
        GTEST_SKIP() << "crypto fixture not found";
    }

    x509_store merged;
    merged.add_certificate(*root);
    merged.add_crl(*base);
    merged.add_crl(*delta);
    EXPECT_EQ(merged.verify(single(*direct), string_view("direct.revocation.test")).error, x509_verify_error::revoked);
    EXPECT_TRUE(merged.verify(single(*direct_revoked), string_view()));

    x509_store base_only;
    base_only.add_certificate(*root);
    base_only.add_crl(*base);
    base_only.add_crl(*bad_base);
    EXPECT_EQ(base_only.verify(single(*direct_revoked), string_view()).error, x509_verify_error::revoked);
    EXPECT_TRUE(base_only.verify(single(*direct), string_view()));
    base_only.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(base_only.verify(single(*direct), string_view()).error, x509_verify_error::invalid_chain);

    x509_store delta_only;
    delta_only.add_certificate(*root);
    delta_only.add_crl(*delta);
    EXPECT_TRUE(delta_only.verify(single(*direct), string_view()));
    delta_only.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(delta_only.verify(single(*direct), string_view()).error, x509_verify_error::invalid_chain);
}

TEST(CRLTest, ParsesIssuingDistributionPointScope) {
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_direct.crt");
    const optional<x509_cert> intermediate = fixture_cert("revocation_intermediate.crt");
    const optional<crl> user = fixture_crl_der("revocation_idp_user.crl");
    const optional<crl> ca = fixture_crl_der("revocation_idp_ca.crl");
    const optional<crl> reasons = fixture_crl_der("revocation_idp_reasons.crl");
    if (!leaf || !intermediate || !user || !ca || !reasons) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    ASSERT_TRUE(user->has_issuing_distribution_point());
    ASSERT_TRUE(user->scope().has_value());
    EXPECT_TRUE(user->scope()->only_contains_user_certs);
    EXPECT_FALSE(user->scope()->indirect_crl);
    EXPECT_TRUE(user->applies_to(*leaf));
    EXPECT_FALSE(user->applies_to(*intermediate));
    EXPECT_TRUE(user->covers_all_revocation_reasons());

    ASSERT_TRUE(ca->scope().has_value());
    EXPECT_TRUE(ca->scope()->only_contains_ca_certs);
    EXPECT_FALSE(ca->applies_to(*leaf));
    EXPECT_TRUE(ca->applies_to(*intermediate));

    ASSERT_TRUE(reasons->scope().has_value());
    EXPECT_TRUE(reasons->scope()->only_some_reasons);
    EXPECT_EQ(reasons->scope()->reasons & 0x02U, 0x02U);
    EXPECT_FALSE(reasons->covers_all_revocation_reasons());

    const optional<crl> attribute = fixture_crl_der("revocation_idp_attribute.crl");
    if (attribute) {
        ASSERT_TRUE(attribute->scope().has_value());
        EXPECT_TRUE(attribute->scope()->only_contains_attribute_certs);
        EXPECT_FALSE(attribute->applies_to(*leaf));
        EXPECT_FALSE(attribute->applies_to(*intermediate));
    }
}

TEST(CRLTest, ParsesFreshestCrlAndCombinationWithIdp) {
    const optional<crl> freshest = fixture_crl_der("revocation_freshest.crl");
    const optional<crl> combined = fixture_crl_der("revocation_idp_user_freshest.crl");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_direct.crt");
    if (!freshest || !combined || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(freshest->has_freshest_crl());
    EXPECT_EQ(freshest->freshest_crl_count(), 1u);
    EXPECT_FALSE(freshest->has_issuing_distribution_point());

    EXPECT_TRUE(combined->has_freshest_crl());
    EXPECT_EQ(combined->freshest_crl_count(), 1u);
    ASSERT_TRUE(combined->scope().has_value());
    EXPECT_TRUE(combined->scope()->only_contains_user_certs);
    EXPECT_TRUE(combined->applies_to(*leaf));
}

TEST(CRLTest, StoreHonorsIdpCertificateType) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> intermediate = fixture_cert("revocation_intermediate_revoked.crt");
    const optional<x509_cert> leaf_under = fixture_cert("revocation_leaf_under_revoked.crt");
    const optional<x509_cert> direct_revoked = fixture_cert("revocation_leaf_direct_revoked.crt");
    const optional<crl> user = fixture_crl_der("revocation_idp_user.crl");
    const optional<crl> ca = fixture_crl_der("revocation_idp_ca.crl");
    if (!root || !intermediate || !leaf_under || !direct_revoked || !user || !ca) {
        GTEST_SKIP() << "crypto fixture not found";
    }

    x509_store user_scope;
    user_scope.add_certificate(*root);
    user_scope.add_crl(*user);
    user_scope.set_revocation_mode(x509_revocation_mode::strict);
    const vector<x509_cert> ca_chain{*leaf_under, *intermediate};
    EXPECT_TRUE(user_scope.verify(ca_chain, string_view()));

    x509_store ca_scope;
    ca_scope.add_certificate(*root);
    ca_scope.add_crl(*ca);
    ca_scope.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_TRUE(ca_scope.verify(single(*direct_revoked), string_view()));
    EXPECT_EQ(ca_scope.verify(ca_chain, string_view()).error, x509_verify_error::revoked);
}

TEST(CRLTest, StoreHonorsPartialReasonScope) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> direct = fixture_cert("revocation_leaf_direct.crt");
    const optional<x509_cert> direct_revoked = fixture_cert("revocation_leaf_direct_revoked.crt");
    const optional<crl> reasons = fixture_crl_der("revocation_idp_reasons.crl");
    if (!root || !direct || !direct_revoked || !reasons) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*reasons);
    EXPECT_EQ(store.verify(single(*direct_revoked), string_view()).error, x509_verify_error::revoked);
    EXPECT_TRUE(store.verify(single(*direct), string_view()));
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(store.verify(single(*direct), string_view()).error, x509_verify_error::invalid_chain);
}

TEST(CRLTest, ParsesIndirectCrlEntries) {
    const optional<x509_cert> intermediate = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> ec_root = fixture_cert("revocation_ec_root.crt");
    const optional<x509_cert> leaf_revoked = fixture_cert("revocation_leaf_revoked.crt");
    const optional<x509_cert> direct_revoked = fixture_cert("revocation_leaf_direct_revoked.crt");
    const optional<crl> indirect = fixture_crl_der("revocation_idp_indirect.crl");
    const optional<crl> other = fixture_crl_der("revocation_idp_indirect_other.crl");
    const optional<crl> inherited = fixture_crl_der("revocation_idp_indirect_default.crl");
    if (!intermediate || !ec_root || !leaf_revoked || !direct_revoked || !indirect || !other || !inherited) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    ASSERT_TRUE(indirect->scope().has_value());
    EXPECT_TRUE(indirect->scope()->indirect_crl);
    const vector<crl_revoked_certificate> entries = indirect->revoked_certificates();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_TRUE(entries[0].has_certificate_issuer);
    EXPECT_EQ(entries[0].certificate_issuer, intermediate->subject().to_string());
    EXPECT_TRUE(indirect->is_revoked(*leaf_revoked));
    EXPECT_FALSE(other->is_revoked(*leaf_revoked));
    EXPECT_TRUE(inherited->is_revoked(*direct_revoked));
    EXPECT_FALSE(inherited->is_revoked(*leaf_revoked));
}

TEST(CRLTest, StoreHandlesIndirectCrl) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> intermediate = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf_revoked = fixture_cert("revocation_leaf_revoked.crt");
    const optional<x509_cert> direct_revoked = fixture_cert("revocation_leaf_direct_revoked.crt");
    const optional<crl> indirect = fixture_crl_der("revocation_idp_indirect.crl");
    const optional<crl> other = fixture_crl_der("revocation_idp_indirect_other.crl");
    const optional<crl> inherited = fixture_crl_der("revocation_idp_indirect_default.crl");
    if (!root || !intermediate || !leaf_revoked || !direct_revoked || !indirect || !other || !inherited) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const vector<x509_cert> chain{*leaf_revoked, *intermediate};

    x509_store store;
    store.add_certificate(*root);
    store.add_crl(*indirect);
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(store.verify(chain, string_view("revoked.revocation.test")).error, x509_verify_error::revoked);

    x509_store other_store;
    other_store.add_certificate(*root);
    other_store.add_crl(*other);
    other_store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_TRUE(other_store.verify(chain, string_view("revoked.revocation.test")));

    x509_store inherited_store;
    inherited_store.add_certificate(*root);
    inherited_store.add_crl(*inherited);
    inherited_store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(inherited_store.verify(single(*direct_revoked), string_view()).error, x509_verify_error::revoked);
}

TEST(CRLTest, DeltaScopeMustMatch) {
    const optional<crl> idp_base = fixture_crl_der("revocation_delta_idp_base.crl");
    const optional<crl> idp_delta = fixture_crl_der("revocation_delta_idp.crl");
    const optional<crl> plain_delta = fixture_crl_der("revocation_delta.crl");
    const optional<crl> plain_base = fixture_crl_der("revocation_delta_base.crl");
    if (!idp_base || !idp_delta || !plain_delta || !plain_base) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const optional<crl> scope_base = fixture_crl_der("revocation_delta_scope_base.crl");
    if (!scope_base) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(idp_delta->is_delta_compatible(*idp_base));
    EXPECT_FALSE(idp_delta->is_delta_compatible(*scope_base));
    EXPECT_FALSE(plain_delta->is_delta_compatible(*idp_base));
    EXPECT_FALSE(idp_delta->is_delta_compatible(*plain_base));
}

TEST(CRLTest, LoadsCrlFile) {
    const optional<path> candidate = fixture_path("revocation_root.crl");
    if (!candidate) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    EXPECT_TRUE(store.load_crl_file(*candidate));
    EXPECT_EQ(store.crl_count(), 1u);
    EXPECT_FALSE(store.load_crl_file(path{"tests/resource/crypto/missing.crl"}));
}

TEST(CRLTest, DefaultConstructedAccessorsAreSafe) {
    crl list;
    EXPECT_FALSE(list.is_valid());
    EXPECT_TRUE(list.der().empty());
    EXPECT_TRUE(list.raw().empty());
    EXPECT_EQ(list.version(), 0u);
    EXPECT_TRUE(list.issuer_name().empty());
    EXPECT_TRUE(list.issuer_der().empty());
    EXPECT_FALSE(list.has_next_update());
    EXPECT_TRUE(list.revoked_certificates().empty());
    EXPECT_EQ(list.revoked_count(), 0u);
    EXPECT_TRUE(list.extensions().empty());
    EXPECT_FALSE(list.is_revoked("01"));
    EXPECT_FALSE(list.is_revoked(string_view("")));
    EXPECT_FALSE(list.is_revoked(x509_cert()));
    EXPECT_FALSE(list.is_delta());
    EXPECT_FALSE(list.crl_number().has_value());
    EXPECT_FALSE(list.base_crl_number().has_value());
    EXPECT_FALSE(list.has_issuing_distribution_point());
    EXPECT_FALSE(list.scope().has_value());
    EXPECT_FALSE(list.has_freshest_crl());
    EXPECT_EQ(list.freshest_crl_count(), 0u);
    EXPECT_FALSE(list.applies_to(x509_cert()));
    EXPECT_TRUE(list.covers_all_revocation_reasons());
    EXPECT_FALSE(list.is_delta_compatible(list));
    EXPECT_FALSE(list.is_revoked_with_delta(x509_cert(), list).has_value());
    EXPECT_FALSE(list.issued_by(x509_cert()));
    EXPECT_FALSE(list.has_unknown_critical_extension());
    EXPECT_FALSE(list.is_time_valid(system_clock::now()));
    EXPECT_FALSE(list.verify_signature(x509_cert()));
}

TEST(CRLTest, ParsesMinimalCrlAndRejectsMalformedFields) {
    auto tlv = [](const byte_t tag, const byte_vector& content) {
        byte_vector out;
        out.push_back(tag);
        if (content.size() < 0x80) {
            out.push_back(static_cast<byte_t>(content.size()));
        } else {
            out.push_back(static_cast<byte_t>(0x81));
            out.push_back(static_cast<byte_t>(content.size()));
        }
        for (const byte_t value: content) {
            out.push_back(value);
        }
        return out;
    };
    auto concat = [](const vector<byte_vector>& parts) {
        byte_vector out;
        for (const auto& part: parts) {
            for (const byte_t value: part) {
                out.push_back(value);
            }
        }
        return out;
    };
    auto seq = [&](const vector<byte_vector>& parts) { return tlv(0x30, concat(parts)); };
    const byte_vector oid = from_hex("06092a864886f70d01010b").value();
    const byte_vector null_value = {0x05, 0x00};
    const byte_vector alg = seq({oid, null_value});
    const byte_vector issuer = seq({});
    const byte_vector this_update =
            tlv(0x17, {0x32, 0x36, 0x31, 0x31, 0x33, 0x30, 0x32, 0x32, 0x31, 0x39, 0x30, 0x34, 0x5A});
    const byte_vector next_update =
            tlv(0x17, {0x33, 0x36, 0x31, 0x31, 0x32, 0x37, 0x32, 0x32, 0x31, 0x39, 0x30, 0x34, 0x5A});
    auto build = [&](const byte_vector& tbs, const byte_vector&, const byte_vector& outer_alg,
                     const byte_vector& signature) { return seq({tbs, outer_alg, signature}); };
    const byte_vector signature = tlv(0x03, {0x00, 0x01, 0x02});
    const byte_vector valid_tbs = seq({alg, issuer, this_update});
    const byte_vector valid_der = build(valid_tbs, alg, alg, signature);
    const optional<crl> parsed = crl::parse(valid_der.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->version(), 1u);
    EXPECT_FALSE(parsed->has_next_update());
    EXPECT_EQ(parsed->revoked_count(), 0u);
    EXPECT_TRUE(crl::parse_pem(pem_encode("CRL", valid_der.view()).view()).has_value());
    EXPECT_TRUE(crl::parse_pem(pem_encode("X509 CRL", valid_der.view()).view()).has_value());
    EXPECT_FALSE(crl::parse_pem(pem_encode("CERTIFICATE", valid_der.view()).view()).has_value());

    const optional<crl> with_dates =
            crl::parse(seq({seq({alg, issuer, this_update, next_update}), alg, signature}).view());
    ASSERT_TRUE(with_dates.has_value());
    EXPECT_TRUE(with_dates->has_next_update());

    EXPECT_FALSE(crl::parse(seq({seq({alg, issuer, this_update}), alg, signature, tlv(0x05, {})}).view()).has_value());
    EXPECT_FALSE(crl::parse(seq({seq({alg, issuer, this_update}), alg, tlv(0x03, {0x01, 0x01})}).view()).has_value());
    EXPECT_FALSE(crl::parse(seq({seq({alg, issuer, this_update}), seq({oid}), signature}).view()).has_value());
    EXPECT_FALSE(crl::parse(seq({seq({alg, tlv(0x30, tlv(0x02, {0x01})), this_update}), alg, signature}).view())
                         .has_value());
    EXPECT_FALSE(crl::parse(seq({seq({alg, issuer, tlv(0x17, {0x32, 0x36})}), alg, signature}).view()).has_value());
    EXPECT_FALSE(crl::parse(seq({seq({alg, issuer, this_update,
                                      tlv(0x17, {0x32, 0x35, 0x31, 0x31, 0x33, 0x30, 0x32, 0x32, 0x31, 0x39, 0x30, 0x34,
                                                 0x5A})}),
                                 alg, signature})
                                    .view())
                         .has_value());

    const byte_vector v2 = tlv(0x02, {0x01});
    const byte_vector bad_entry = seq({v2, alg, issuer, this_update, seq({tlv(0x04, {0x01})})});
    EXPECT_FALSE(crl::parse(build(bad_entry, alg, alg, signature).view()).has_value());
    const byte_vector zero_serial = seq({v2, alg, issuer, this_update, seq({seq({tlv(0x02, {0x00}), this_update})})});
    EXPECT_FALSE(crl::parse(build(zero_serial, alg, alg, signature).view()).has_value());
    const byte_vector negative_serial =
            seq({v2, alg, issuer, this_update, seq({seq({tlv(0x02, {0x80}), this_update})})});
    EXPECT_FALSE(crl::parse(build(negative_serial, alg, alg, signature).view()).has_value());
    const byte_vector bad_date =
            seq({v2, alg, issuer, this_update, seq({seq({tlv(0x02, {0x01}), tlv(0x17, {0x32})})})});
    EXPECT_FALSE(crl::parse(build(bad_date, alg, alg, signature).view()).has_value());
    const byte_vector v1_entry_extension = seq(
            {alg, issuer, this_update, seq({seq({tlv(0x02, {0x01}), this_update, seq({seq({tlv(0x06, {0x2B})})})})})});
    EXPECT_FALSE(crl::parse(build(v1_entry_extension, alg, alg, signature).view()).has_value());
    const byte_vector v1_crl_extension = seq({alg, issuer, this_update, tlv(0xA0, seq({}))});
    EXPECT_FALSE(crl::parse(build(v1_crl_extension, alg, alg, signature).view()).has_value());
    const byte_vector bad_inner_alg = seq({seq({seq({oid}), issuer, this_update}), alg, signature});
    EXPECT_FALSE(crl::parse(bad_inner_alg.view()).has_value());
    const byte_vector trailing = concat({valid_der, tlv(0x05, {})});
    EXPECT_FALSE(crl::parse(trailing.view()).has_value());
    const byte_vector too_many_outer = concat({seq({valid_tbs, alg, signature}), tlv(0x05, {})});
    EXPECT_FALSE(crl::parse(too_many_outer.view()).has_value());
}

TEST(CRLTest, RejectsDuplicateRevokedEntries) {
    const byte_vector v2 = crl_tlv(0x02, {0x01});
    const byte_vector algorithm = crl_algorithm();
    const byte_vector signature = crl_tlv(0x03, {0x00, 0x01, 0x02});
    const byte_vector entry_one = crl_seq({crl_tlv(0x02, {0x01}), crl_this_update()});
    const byte_vector entry_two = crl_seq({crl_tlv(0x02, {0x01}), crl_this_update()});
    const byte_vector duplicate =
            crl_seq({crl_seq({v2, algorithm, crl_issuer(), crl_this_update(), crl_seq({entry_one, entry_two})}),
                     algorithm, signature});
    EXPECT_FALSE(crl::parse(duplicate.view()).has_value());

    const byte_vector entry_leading_zero = crl_seq({crl_tlv(0x02, {0x00, 0x01}), crl_this_update()});
    const byte_vector duplicate_encoding = crl_seq(
            {crl_seq({v2, algorithm, crl_issuer(), crl_this_update(), crl_seq({entry_one, entry_leading_zero})}),
             algorithm, signature});
    EXPECT_FALSE(crl::parse(duplicate_encoding.view()).has_value());

    const byte_vector distinct =
            crl_seq({crl_seq({v2, algorithm, crl_issuer(), crl_this_update(),
                              crl_seq({entry_one, crl_seq({crl_tlv(0x02, {0x02}), crl_this_update()})})}),
                     algorithm, signature});
    const optional<crl> parsed = crl::parse(distinct.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->revoked_count(), 2u);
}

TEST(CRLTest, RejectsCriticalUnhandledExtensions) {
    const byte_vector v2 = crl_tlv(0x02, {0x01});
    const byte_vector algorithm = crl_algorithm();
    const byte_vector signature = crl_tlv(0x03, {0x00, 0x01, 0x02});
    const byte_vector hold_instruction = from_hex("551d17").value();
    const byte_vector invalidity_date = from_hex("551d18").value();
    const byte_vector authority_key_id = from_hex("551d23").value();

    auto entry_crl = [&](const byte_vector& oid, const bool critical) {
        const byte_vector entry_extensions = crl_seq({crl_extension_tlv(oid, crl_tlv(0x05, {}), critical)});
        const byte_vector entry = crl_seq({crl_tlv(0x02, {0x01}), crl_this_update(), entry_extensions});
        return crl_seq(
                {crl_seq({v2, algorithm, crl_issuer(), crl_this_update(), crl_seq({entry})}), algorithm, signature});
    };
    auto crl_level = [&](const byte_vector& oid, const bool critical) {
        const byte_vector extensions = crl_tlv(0xA0, crl_seq({crl_extension_tlv(oid, crl_tlv(0x05, {}), critical)}));
        return crl_seq({crl_seq({v2, algorithm, crl_issuer(), crl_this_update(), extensions}), algorithm, signature});
    };

    const optional<crl> critical_hold = crl::parse(entry_crl(hold_instruction, true).view());
    ASSERT_TRUE(critical_hold.has_value());
    EXPECT_TRUE(critical_hold->has_unknown_critical_extension());
    const optional<crl> critical_invalidity = crl::parse(entry_crl(invalidity_date, true).view());
    ASSERT_TRUE(critical_invalidity.has_value());
    EXPECT_TRUE(critical_invalidity->has_unknown_critical_extension());
    const optional<crl> noncritical_hold = crl::parse(entry_crl(hold_instruction, false).view());
    ASSERT_TRUE(noncritical_hold.has_value());
    EXPECT_FALSE(noncritical_hold->has_unknown_critical_extension());
    const optional<crl> noncritical_invalidity = crl::parse(entry_crl(invalidity_date, false).view());
    ASSERT_TRUE(noncritical_invalidity.has_value());
    EXPECT_FALSE(noncritical_invalidity->has_unknown_critical_extension());

    const optional<crl> critical_authority = crl::parse(crl_level(authority_key_id, true).view());
    ASSERT_TRUE(critical_authority.has_value());
    EXPECT_TRUE(critical_authority->has_unknown_critical_extension());
    const optional<crl> noncritical_authority = crl::parse(crl_level(authority_key_id, false).view());
    ASSERT_TRUE(noncritical_authority.has_value());
    EXPECT_FALSE(noncritical_authority->has_unknown_critical_extension());
}

TEST(CRLTest, RejectsTimesWithoutSeconds) {
    const byte_vector v2 = crl_tlv(0x02, {0x01});
    const byte_vector algorithm = crl_algorithm();
    const byte_vector signature = crl_tlv(0x03, {0x00, 0x01, 0x02});
    const byte_vector utc_without_seconds = crl_tlv(0x17, crl_ascii("2611302219Z"));
    const byte_vector generalized_without_seconds = crl_tlv(0x18, crl_ascii("202611302219Z"));
    EXPECT_FALSE(
            crl::parse(crl_seq({crl_seq({algorithm, crl_issuer(), utc_without_seconds}), algorithm, signature}).view())
                    .has_value());
    EXPECT_FALSE(
            crl::parse(crl_seq({crl_seq({algorithm, crl_issuer(), generalized_without_seconds}), algorithm, signature})
                               .view())
                    .has_value());
    EXPECT_FALSE(crl::parse(crl_seq({crl_seq({algorithm, crl_issuer(), crl_this_update(), utc_without_seconds}),
                                     algorithm, signature})
                                    .view())
                         .has_value());
    const byte_vector bad_entry_date =
            crl_seq({v2, algorithm, crl_issuer(), crl_this_update(),
                     crl_seq({crl_seq({crl_tlv(0x02, {0x01}), generalized_without_seconds})})});
    EXPECT_FALSE(crl::parse(crl_wrap(bad_entry_date).view()).has_value());
}

TEST(CRLTest, MatchesCrlDistributionPointNames) {
    const string uri_text = "http://crl.example.com/a.crl";
    const string other_uri_text = "http://crl.example.com/other.crl";
    const auto certificate = parse_crl_dp_certificate(
            {crl_extension_tlv(crl_dp_extension_oid(), crl_dp_extension_value(uri_text.view()), false)});
    ASSERT_TRUE(certificate.has_value());

    const optional<crl> matching =
            crl::parse(crl_with_idp_extension_value(crl_idp_extension_value(uri_text.view())).view());
    ASSERT_TRUE(matching.has_value());
    EXPECT_TRUE(matching->has_issuing_distribution_point());
    EXPECT_TRUE(matching->applies_to(*certificate));

    const optional<crl> different =
            crl::parse(crl_with_idp_extension_value(crl_idp_extension_value(other_uri_text.view())).view());
    ASSERT_TRUE(different.has_value());
    EXPECT_FALSE(different->applies_to(*certificate));

    const optional<crl> no_name = crl::parse(crl_with_idp_extension_value(crl_seq({crl_tlv(0x81, {0xFF})})).view());
    ASSERT_TRUE(no_name.has_value());
    EXPECT_TRUE(no_name->applies_to(*certificate));
}

TEST(CRLTest, RejectsMissingCrlDistributionPointNames) {
    const string uri_text = "http://crl.example.com/a.crl";
    const optional<crl> idp = crl::parse(crl_with_idp_extension_value(crl_idp_extension_value(uri_text.view())).view());
    ASSERT_TRUE(idp.has_value());

    const auto no_extension = parse_crl_dp_certificate({});
    ASSERT_TRUE(no_extension.has_value());
    EXPECT_FALSE(idp->applies_to(*no_extension));

    const byte_vector missing_name = crl_seq({crl_seq({})});
    const auto with_missing_name =
            parse_crl_dp_certificate({crl_extension_tlv(crl_dp_extension_oid(), missing_name, false)});
    ASSERT_TRUE(with_missing_name.has_value());
    EXPECT_FALSE(idp->applies_to(*with_missing_name));
}

TEST(CRLTest, FailsClosedOnDuplicateRelativeAndUnsupportedDistributionPoints) {
    const string uri_text = "http://crl.example.com/a.crl";
    const byte_vector uri = crl_ascii(uri_text.view());
    const optional<crl> idp = crl::parse(crl_with_idp_extension_value(crl_idp_extension_value(uri_text.view())).view());
    ASSERT_TRUE(idp.has_value());

    const byte_vector duplicate_extension_value = crl_dp_extension_value(uri_text.view());
    const auto duplicate_extension =
            parse_crl_dp_certificate({crl_extension_tlv(crl_dp_extension_oid(), duplicate_extension_value, false),
                                      crl_extension_tlv(crl_dp_extension_oid(), duplicate_extension_value, false)});
    ASSERT_TRUE(duplicate_extension.has_value());
    EXPECT_FALSE(idp->applies_to(*duplicate_extension));

    const byte_vector duplicate_dp_entries = crl_seq({crl_seq({crl_tlv(0xA0, crl_full_name(uri_text.view()))}),
                                                      crl_seq({crl_tlv(0xA0, crl_full_name(uri_text.view()))})});
    const auto duplicate_entries =
            parse_crl_dp_certificate({crl_extension_tlv(crl_dp_extension_oid(), duplicate_dp_entries, false)});
    ASSERT_TRUE(duplicate_entries.has_value());
    EXPECT_FALSE(idp->applies_to(*duplicate_entries));

    const byte_vector duplicate_general_name_value =
            crl_seq({crl_seq({crl_tlv(0xA0, crl_tlv(0xA0, crl_concat({crl_tlv(0x86, uri), crl_tlv(0x86, uri)})))})});
    const auto duplicate_general_name =
            parse_crl_dp_certificate({crl_extension_tlv(crl_dp_extension_oid(), duplicate_general_name_value, false)});
    ASSERT_TRUE(duplicate_general_name.has_value());
    EXPECT_FALSE(idp->applies_to(*duplicate_general_name));

    const byte_vector relative_value = crl_seq({crl_seq({crl_tlv(0xA0, crl_tlv(0xA1, {}))})});
    const auto relative = parse_crl_dp_certificate({crl_extension_tlv(crl_dp_extension_oid(), relative_value, false)});
    ASSERT_TRUE(relative.has_value());
    EXPECT_FALSE(idp->applies_to(*relative));

    const byte_vector unsupported_value =
            crl_seq({crl_seq({crl_tlv(0xA0, crl_tlv(0xA0, crl_tlv(0x82, crl_ascii("example.com"))))})});
    const auto unsupported =
            parse_crl_dp_certificate({crl_extension_tlv(crl_dp_extension_oid(), unsupported_value, false)});
    ASSERT_TRUE(unsupported.has_value());
    EXPECT_FALSE(idp->applies_to(*unsupported));

    const byte_vector relative_idp_value = crl_seq({crl_tlv(0xA0, crl_tlv(0xA1, {}))});
    const optional<crl> relative_idp = crl::parse(crl_with_idp_extension_value(relative_idp_value).view());
    ASSERT_TRUE(relative_idp.has_value());
    const auto relative_idp_certificate = parse_crl_dp_certificate(
            {crl_extension_tlv(crl_dp_extension_oid(), crl_dp_extension_value(uri_text.view()), false)});
    ASSERT_TRUE(relative_idp_certificate.has_value());
    EXPECT_FALSE(relative_idp->applies_to(*relative_idp_certificate));

    const byte_vector unsupported_idp_value =
            crl_seq({crl_tlv(0xA0, crl_tlv(0xA0, crl_tlv(0x82, crl_ascii("example.com"))))});
    const optional<crl> unsupported_idp = crl::parse(crl_with_idp_extension_value(unsupported_idp_value).view());
    ASSERT_TRUE(unsupported_idp.has_value());
    const auto unsupported_idp_certificate = parse_crl_dp_certificate(
            {crl_extension_tlv(crl_dp_extension_oid(), crl_dp_extension_value(uri_text.view()), false)});
    ASSERT_TRUE(unsupported_idp_certificate.has_value());
    EXPECT_FALSE(unsupported_idp->applies_to(*unsupported_idp_certificate));
}

TEST(CRLTest, MatchesDirectoryNameDistributionPoints) {
    const byte_vector cert_name = crl_directory_name("CRL Name");
    const byte_vector idp_name = crl_directory_name("  crl   name ");
    const byte_vector other_name = crl_directory_name("Other CRL");
    const byte_vector cert_general_name = crl_tlv(0xA4, cert_name);
    const byte_vector idp_general_name = crl_tlv(0xA4, idp_name);
    const byte_vector other_general_name = crl_tlv(0xA4, other_name);
    const byte_vector cert_value = crl_seq({crl_seq({crl_tlv(0xA0, crl_tlv(0xA0, cert_general_name))})});
    const auto certificate = parse_crl_dp_certificate({crl_extension_tlv(crl_dp_extension_oid(), cert_value, false)});
    ASSERT_TRUE(certificate.has_value());

    const byte_vector idp_value = crl_seq({crl_tlv(0xA0, crl_tlv(0xA0, idp_general_name))});
    const optional<crl> idp = crl::parse(crl_with_idp_extension_value(idp_value).view());
    ASSERT_TRUE(idp.has_value());
    EXPECT_TRUE(idp->applies_to(*certificate));

    const byte_vector other_value = crl_seq({crl_tlv(0xA0, crl_tlv(0xA0, other_general_name))});
    const optional<crl> other = crl::parse(crl_with_idp_extension_value(other_value).view());
    ASSERT_TRUE(other.has_value());
    EXPECT_FALSE(other->applies_to(*certificate));
}
