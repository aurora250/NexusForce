#include <NeForce/core/crypto/ocsp.hpp>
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

    optional<ocsp_response> fixture_ocsp(const string_view name) {
        const optional<byte_vector> data = fixture_bytes(name);
        if (!data) {
            return none;
        }
        return ocsp_response::parse(const_byte_view(data->data(), data->size()));
    }

    vector<x509_cert> single(const x509_cert& certificate) { return vector<x509_cert>{certificate}; }

    vector<x509_cert> chained(const x509_cert& leaf, const x509_cert& issuer) {
        return vector<x509_cert>{leaf, issuer};
    }

    bool same_bytes(const byte_vector& lhs, const const_byte_view rhs) {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        for (size_t i = 0; i < lhs.size(); ++i) {
            if (lhs[i] != rhs[i]) {
                return false;
            }
        }
        return true;
    }

    optional<ocsp_request> fixture_request(const string_view name) {
        const optional<byte_vector> data = fixture_bytes(name);
        if (!data) {
            return none;
        }
        return ocsp_request::parse(const_byte_view(data->data(), data->size()));
    }

    byte_vector ocsp_tlv(const byte_t tag, const byte_vector& content) {
        byte_vector out;
        out.push_back(tag);
        if (content.size() < 0x80) {
            out.push_back(static_cast<byte_t>(content.size()));
        } else if (content.size() < 0x100) {
            out.push_back(0x81);
            out.push_back(static_cast<byte_t>(content.size()));
        } else if (content.size() < 0x10000) {
            out.push_back(0x82);
            out.push_back(static_cast<byte_t>((content.size() >> 8) & 0xFF));
            out.push_back(static_cast<byte_t>(content.size() & 0xFF));
        } else {
            out.push_back(0x83);
            out.push_back(static_cast<byte_t>((content.size() >> 16) & 0xFF));
            out.push_back(static_cast<byte_t>((content.size() >> 8) & 0xFF));
            out.push_back(static_cast<byte_t>(content.size() & 0xFF));
        }
        for (const byte_t value: content) {
            out.push_back(value);
        }
        return out;
    }

    byte_vector ocsp_concat(const vector<byte_vector>& parts) {
        byte_vector out;
        for (const byte_vector& part: parts) {
            for (const byte_t value: part) {
                out.push_back(value);
            }
        }
        return out;
    }

    byte_vector ocsp_seq(const vector<byte_vector>& parts) { return ocsp_tlv(0x30, ocsp_concat(parts)); }

    byte_vector ocsp_ascii(const char* text) {
        byte_vector out;
        for (size_t i = 0; text[i] != '\0'; ++i) {
            out.push_back(static_cast<byte_t>(text[i]));
        }
        return out;
    }

    byte_vector ocsp_octet(const byte_vector& value) { return ocsp_tlv(0x04, value); }

    byte_vector ocsp_integer(const byte_vector& value) { return ocsp_tlv(0x02, value); }

    byte_vector ocsp_oid(const char* hex) { return from_hex(hex).value(); }

    byte_vector ocsp_algorithm() { return ocsp_seq({ocsp_oid("0609608648016503040201"), ocsp_tlv(0x05, {})}); }

    byte_vector ocsp_signature_algorithm() {
        return ocsp_seq({ocsp_oid("06092a864886f70d01010b"), ocsp_tlv(0x05, {})});
    }

    byte_vector ocsp_dummy_spki() {
        const byte_vector key_algorithm = ocsp_seq({ocsp_oid("06032a0304"), ocsp_tlv(0x05, {})});
        return ocsp_seq({key_algorithm, ocsp_tlv(0x03, {0x00, 0x01, 0x02})});
    }

    byte_vector ocsp_gen_time_text(const char* text) { return ocsp_tlv(0x18, ocsp_ascii(text)); }

    byte_vector ocsp_gen_time() { return ocsp_gen_time_text("20261130000000Z"); }

    byte_vector ocsp_digest(const byte_t fill) { return ocsp_octet(byte_vector(32, fill)); }

    byte_vector ocsp_build_cert_id(const byte_vector& algorithm, const byte_vector& name_hash,
                                   const byte_vector& key_hash, const byte_vector& serial) {
        return ocsp_seq({algorithm, name_hash, key_hash, serial});
    }

    byte_vector ocsp_valid_cert_id() {
        return ocsp_build_cert_id(ocsp_algorithm(), ocsp_digest(0xAA), ocsp_digest(0xBB), ocsp_integer({0x01}));
    }

    byte_vector ocsp_good_single() { return ocsp_seq({ocsp_valid_cert_id(), ocsp_tlv(0x80, {}), ocsp_gen_time()}); }

    byte_vector ocsp_responder_name(const byte_vector& name) { return ocsp_tlv(0xA1, name); }

    byte_vector ocsp_basic(const byte_vector& tbs, const byte_vector& algorithm, const byte_vector& signature,
                           const byte_vector& certificates = byte_vector()) {
        vector<byte_vector> parts{tbs, algorithm, signature};
        if (!certificates.empty()) {
            parts.push_back(certificates);
        }
        return ocsp_seq(parts);
    }

    byte_vector ocsp_response_bytes(const byte_vector& basic) {
        return ocsp_tlv(0xA0, ocsp_seq({ocsp_oid("06092b0601050507300101"), ocsp_octet(basic)}));
    }

    byte_vector ocsp_envelope(const byte_vector& basic) {
        return ocsp_seq({ocsp_tlv(0x0A, {0x00}), ocsp_response_bytes(basic)});
    }

    byte_vector ocsp_default_signature() { return ocsp_tlv(0x03, {0x00, 0x01, 0x02}); }

    byte_vector ocsp_default_tbs(const byte_vector& responder, const byte_vector& responses,
                                 const byte_vector& extensions = byte_vector()) {
        vector<byte_vector> parts{responder, ocsp_gen_time(), responses};
        if (!extensions.empty()) {
            parts.push_back(extensions);
        }
        return ocsp_seq(parts);
    }

    byte_vector ocsp_valid_response() {
        const byte_vector tbs = ocsp_default_tbs(ocsp_responder_name(ocsp_seq({})), ocsp_seq({ocsp_good_single()}));
        return ocsp_envelope(ocsp_basic(tbs, ocsp_algorithm(), ocsp_default_signature()));
    }

    byte_vector ocsp_extension_tlv(const byte_vector& oid, const byte_vector& value, const bool critical) {
        vector<byte_vector> parts{oid};
        if (critical) {
            parts.push_back(ocsp_tlv(0x01, {0xFF}));
        }
        parts.push_back(ocsp_octet(value));
        return ocsp_seq(parts);
    }

    byte_vector ocsp_synthetic_certificate(const byte_vector& issuer, const byte_vector& subject,
                                           const vector<byte_vector>& extensions, const byte_vector& serial,
                                           const char* not_before, const char* not_after,
                                           const byte_vector& spki = byte_vector()) {
        const byte_vector algorithm = ocsp_algorithm();
        vector<byte_vector> tbs_parts;
        tbs_parts.push_back(ocsp_tlv(0xA0, ocsp_integer({0x02})));
        tbs_parts.push_back(ocsp_integer(serial));
        tbs_parts.push_back(algorithm);
        tbs_parts.push_back(issuer);
        tbs_parts.push_back(ocsp_seq({ocsp_tlv(0x17, ocsp_ascii(not_before)), ocsp_tlv(0x17, ocsp_ascii(not_after))}));
        tbs_parts.push_back(subject);
        tbs_parts.push_back(spki.empty() ? ocsp_seq({}) : spki);
        if (!extensions.empty()) {
            tbs_parts.push_back(ocsp_tlv(0xA3, ocsp_seq(extensions)));
        }
        return ocsp_seq({ocsp_seq(tbs_parts), algorithm, ocsp_default_signature()});
    }

    byte_vector ocsp_directory_name(const char* common_name) {
        const byte_vector attribute = ocsp_seq({ocsp_oid("0603550403"), ocsp_tlv(0x0C, ocsp_ascii(common_name))});
        return ocsp_seq({ocsp_tlv(0x31, attribute)});
    }

    vector<byte_vector> ocsp_responder_extensions(const bool ocspsigning, const bool digital_signature,
                                                  const bool unknown_critical = false) {
        vector<byte_vector> extensions;
        if (ocspsigning) {
            const byte_vector eku_value = ocsp_seq({ocsp_oid("06082b06010505070309")});
            extensions.push_back(ocsp_extension_tlv(ocsp_oid("0603551d25"), eku_value, false));
        }
        if (digital_signature) {
            extensions.push_back(ocsp_extension_tlv(ocsp_oid("0603551d0f"), ocsp_tlv(0x03, {0x07, 0x80}), true));
        }
        if (unknown_critical) {
            extensions.push_back(ocsp_extension_tlv(ocsp_oid("06032a0304"), ocsp_tlv(0x05, {}), true));
        }
        return extensions;
    }

    byte_vector ocsp_certificate_subject_name(const x509_cert& certificate) {
        der_reader reader(certificate.raw());
        asn1_element top;
        asn1_element tbs;
        if (!reader.next(top) || !reader.enter(top) || !reader.next(tbs)) {
            return {};
        }
        der_reader tbs_reader(tbs.raw);
        asn1_element body;
        asn1_element element;
        if (!tbs_reader.next(body) || !tbs_reader.enter(body) || !tbs_reader.next(element)) {
            return {};
        }
        if (element.tag_class == asn1_class::context && element.tag_number == 0) {
            if (!tbs_reader.next(element)) {
                return {};
            }
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
        return byte_vector(element.raw.begin(), element.raw.end());
    }

    optional<byte_vector> ocsp_with_certificates(const string_view name, const vector<byte_vector>& certificates) {
        const optional<byte_vector> data = fixture_bytes(name);
        if (!data) {
            return none;
        }
        der_reader reader(data->view());
        asn1_element top;
        asn1_element status_element;
        asn1_element response_bytes;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top) || !reader.next(status_element) ||
            !reader.next(response_bytes)) {
            return none;
        }
        der_reader bytes_reader(response_bytes.raw);
        asn1_element context;
        asn1_element sequence_element;
        if (!bytes_reader.next(context) || !bytes_reader.enter(context) || !bytes_reader.next(sequence_element)) {
            return none;
        }
        der_reader sequence_reader(sequence_element.raw);
        asn1_element sequence;
        asn1_element type_element;
        asn1_element octet;
        if (!sequence_reader.next(sequence) || !sequence_reader.enter(sequence) ||
            !sequence_reader.next(type_element) || !sequence_reader.next(octet)) {
            return none;
        }
        der_reader basic_reader(octet.value);
        asn1_element basic;
        asn1_element tbs;
        asn1_element algorithm_element;
        asn1_element signature_element;
        if (!basic_reader.next(basic) || !basic_reader.enter(basic) || !basic_reader.next(tbs) ||
            !basic_reader.next(algorithm_element) || !basic_reader.next(signature_element)) {
            return none;
        }
        vector<byte_vector> parts{tbs.raw, algorithm_element.raw, signature_element.raw};
        if (!certificates.empty()) {
            parts.push_back(ocsp_tlv(0xA0, ocsp_seq(certificates)));
        }
        const byte_vector basic_der = ocsp_seq(parts);
        const byte_vector new_bytes = ocsp_tlv(0xA0, ocsp_seq({type_element.raw, ocsp_octet(basic_der)}));
        return ocsp_seq({status_element.raw, new_bytes});
    }
} // namespace


TEST(OCSPTest, ParsesSuccessfulGoodResponse) {
    const optional<ocsp_response> response = fixture_ocsp("ocsp_good_sha256.der");
    if (!response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(response->is_valid());
    EXPECT_TRUE(response->is_successful());
    EXPECT_FALSE(response->has_contradictory_responses());
    EXPECT_EQ(response->status(), ocsp_response_status::successful);
    EXPECT_EQ(response->responder_id_type(), ocsp_responder_id_type::by_name);
    EXPECT_GT(response->responder_name().size(), 0u);
    EXPECT_EQ(response->responder_key_hash().size(), 0u);
    EXPECT_GT(response->produced_at(), system_clock::time_point());
    EXPECT_FALSE(response->has_unknown_critical_extension());
    EXPECT_FALSE(response->certificates().empty());

    const vector<ocsp_single_response> entries = response->responses();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].cert_id.hash_algorithm, digest_algorithm::sha256);
    EXPECT_EQ(entries[0].cert_id.serial_number, "3001");
    EXPECT_EQ(entries[0].cert_id.issuer_name_hash.size(), 32u);
    EXPECT_EQ(entries[0].cert_id.issuer_key_hash.size(), 32u);
    EXPECT_EQ(entries[0].status, ocsp_certificate_status::good);
    EXPECT_TRUE(entries[0].has_next_update);
    EXPECT_TRUE(entries[0].is_time_valid(system_clock::now()));
    EXPECT_FALSE(entries[0].has_unknown_critical_extension);
}

TEST(OCSPTest, MatchesCertIdWithSha1AndSha256) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<x509_cert> revoked = fixture_cert("revocation_leaf_revoked.crt");
    const optional<ocsp_response> sha256_response = fixture_ocsp("ocsp_good_sha256.der");
    const optional<ocsp_response> sha1_response = fixture_ocsp("ocsp_good_sha1.der");
    if (!issuer || !root || !good || !revoked || !sha256_response || !sha1_response) {
        GTEST_SKIP() << "crypto fixture not found";
    }

    const optional<ocsp_single_response> matched = sha256_response->find_status(*good, *issuer);
    ASSERT_TRUE(matched.has_value());
    EXPECT_EQ(matched->status, ocsp_certificate_status::good);
    EXPECT_FALSE(sha256_response->find_status(*revoked, *issuer).has_value());
    EXPECT_FALSE(sha256_response->find_status(*good, *root).has_value());

    const optional<ocsp_single_response> sha1_matched = sha1_response->find_status(*good, *issuer);
    ASSERT_TRUE(sha1_matched.has_value());
    EXPECT_EQ(sha1_matched->cert_id.hash_algorithm, digest_algorithm::sha1);
    EXPECT_EQ(sha1_matched->cert_id.issuer_name_hash.size(), 20u);
    EXPECT_EQ(sha1_matched->status, ocsp_certificate_status::good);
}

TEST(OCSPTest, VerifiesDelegatedResponder) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_delegated_sha256.der");
    if (!issuer || !root || !good || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_EQ(response->responder_id_type(), ocsp_responder_id_type::by_name);
    EXPECT_TRUE(response->verify_signature(*issuer));
    EXPECT_FALSE(response->verify_signature(*root));
    EXPECT_FALSE(response->certificates().empty());
    const optional<ocsp_single_response> matched = response->find_status(*good, *issuer);
    ASSERT_TRUE(matched.has_value());
    EXPECT_EQ(matched->status, ocsp_certificate_status::good);
}

TEST(OCSPTest, VerifiesDelegatedResponderByKey) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_delegated_keyid.der");
    if (!issuer || !good || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_EQ(response->responder_id_type(), ocsp_responder_id_type::by_key);
    EXPECT_EQ(response->responder_key_hash().size(), 20u);
    EXPECT_TRUE(response->verify_signature(*issuer));
    EXPECT_TRUE(response->find_status(*good, *issuer).has_value());
}

TEST(OCSPTest, RejectsForeignResponder) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_foreign_signer.der");
    if (!issuer || !good || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(response->is_successful());
    EXPECT_FALSE(response->verify_signature(*issuer));
    EXPECT_TRUE(response->find_status(*good, *issuer).has_value());
}

TEST(OCSPTest, RejectsCorruptedSignature) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_badsig.der");
    if (!issuer || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(response->is_successful());
    EXPECT_FALSE(response->verify_signature(*issuer));
}

TEST(OCSPTest, ReportsExpiredResponse) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_expired.der");
    if (!issuer || !good || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(response->verify_signature(*issuer));
    const optional<ocsp_single_response> matched = response->find_status(*good, *issuer);
    ASSERT_TRUE(matched.has_value());
    EXPECT_EQ(matched->status, ocsp_certificate_status::good);
    EXPECT_TRUE(matched->has_next_update);
    EXPECT_FALSE(matched->is_time_valid(system_clock::now()));
}

TEST(OCSPTest, ReportsUnknownCertificateStatus) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> unknown_leaf = fixture_cert("revocation_leaf_unknown.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_unknown_sha256.der");
    if (!issuer || !unknown_leaf || !good || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const optional<ocsp_single_response> matched = response->find_status(*unknown_leaf, *issuer);
    ASSERT_TRUE(matched.has_value());
    EXPECT_EQ(matched->status, ocsp_certificate_status::unknown);
    EXPECT_FALSE(response->find_status(*good, *issuer).has_value());
    EXPECT_TRUE(response->verify_signature(*issuer));
}

TEST(OCSPTest, RejectsMalformedEncoding) {
    const optional<ocsp_response> response = fixture_ocsp("ocsp_good_sha256.der");
    const optional<x509_cert> certificate = fixture_cert("revocation_root.crt");
    if (!response || !certificate) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    const byte_vector der = response->der();
    byte_vector trailing = der;
    trailing.push_back(0x00);
    EXPECT_FALSE(ocsp_response::parse(const_byte_view(trailing.data(), trailing.size())).has_value());
    EXPECT_FALSE(ocsp_response::parse(const_byte_view(der.data(), der.size() - 1)).has_value());
    EXPECT_FALSE(ocsp_response::parse(const_byte_view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(certificate->raw()).has_value());

    const string pem = pem_encode("OCSP RESPONSE", response->raw());
    const optional<ocsp_response> from_pem = ocsp_response::parse_pem(pem.view());
    ASSERT_TRUE(from_pem.has_value());
    EXPECT_TRUE(from_pem->is_successful());
    EXPECT_FALSE(ocsp_response::parse_pem(string_view()).has_value());
}

TEST(OCSPTest, StoreRejectsCertificateRevokedByOcsp) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> revoked = fixture_cert("revocation_leaf_revoked.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_revoked_sha256.der");
    if (!issuer || !root || !revoked || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_ocsp_response(*response);
    EXPECT_EQ(store.ocsp_response_count(), 1u);
    EXPECT_EQ(store.verify(chained(*revoked, *issuer), string_view("revoked.revocation.test")).error,
              x509_verify_error::revoked);
}

TEST(OCSPTest, RejectsContradictoryDuplicateCertId) {
    const optional<byte_vector> data = fixture_bytes("ocsp_contradictory.der");
    ASSERT_TRUE(data.has_value()) << "ocsp_contradictory.der";
    const optional<ocsp_response> response = ocsp_response::parse(data->view());
    ASSERT_TRUE(response.has_value());
    EXPECT_TRUE(response->is_successful());
    EXPECT_TRUE(response->has_contradictory_responses());

    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    ASSERT_TRUE(leaf.has_value());
    ASSERT_TRUE(issuer.has_value());
    EXPECT_FALSE(response->find_status(*leaf, *issuer).has_value());
}

TEST(OCSPTest, RejectsNonRfc5280TimeEncoding) {
    const optional<byte_vector> data = fixture_bytes("ocsp_bad_time.der");
    ASSERT_TRUE(data.has_value()) << "ocsp_bad_time.der";
    // A GeneralizedTime with a numeric UTC offset is legal X.680 but not RFC 5280; it must
    // invalidate the response instead of being treated as an unparsable-but-valid timestamp.
    EXPECT_FALSE(ocsp_response::parse(data->view()).has_value());
}

TEST(OCSPTest, StoreRejectsContradictoryOcspResponse) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<byte_vector> data = fixture_bytes("ocsp_contradictory.der");
    ASSERT_TRUE(issuer.has_value());
    ASSERT_TRUE(root.has_value());
    ASSERT_TRUE(good.has_value());
    ASSERT_TRUE(data.has_value());
    const optional<ocsp_response> response = ocsp_response::parse(data->view());
    ASSERT_TRUE(response.has_value());

    x509_store store;
    store.add_certificate(*root);
    store.add_ocsp_response(*response);
    EXPECT_EQ(store.ocsp_response_count(), 1u);
    EXPECT_EQ(store.verify(chained(*good, *issuer), string_view()).error, x509_verify_error::invalid_chain);
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(store.verify(chained(*good, *issuer), string_view()).error, x509_verify_error::invalid_chain);
}

TEST(OCSPTest, StoreAcceptsGoodOcspStatus) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_good_sha256.der");
    if (!issuer || !root || !good || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_ocsp_response(*response);
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_TRUE(store.verify(chained(*good, *issuer), string_view("valid.revocation.test")));
}

TEST(OCSPTest, StoreAppliesStrictOcspMode) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> good = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> badsig = fixture_ocsp("ocsp_badsig.der");
    const optional<ocsp_response> expired = fixture_ocsp("ocsp_expired.der");
    const optional<ocsp_response> foreign = fixture_ocsp("ocsp_foreign_signer.der");
    if (!issuer || !root || !good || !badsig || !expired || !foreign) {
        GTEST_SKIP() << "crypto fixture not found";
    }

    x509_store corrupted;
    corrupted.add_certificate(*root);
    corrupted.add_ocsp_response(*badsig);
    EXPECT_TRUE(corrupted.verify(chained(*good, *issuer), string_view()));
    corrupted.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(corrupted.verify(chained(*good, *issuer), string_view()).error, x509_verify_error::bad_signature);

    x509_store stale;
    stale.add_certificate(*root);
    stale.add_ocsp_response(*expired);
    EXPECT_TRUE(stale.verify(chained(*good, *issuer), string_view()));
    stale.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(stale.verify(chained(*good, *issuer), string_view()).error, x509_verify_error::expired);

    x509_store untrusted;
    untrusted.add_certificate(*root);
    untrusted.add_ocsp_response(*foreign);
    untrusted.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(untrusted.verify(chained(*good, *issuer), string_view()).error, x509_verify_error::bad_signature);
}

TEST(OCSPTest, StoreReportsUnknownOcspStatusInStrictMode) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> unknown_leaf = fixture_cert("revocation_leaf_unknown.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_unknown_sha256.der");
    if (!issuer || !root || !unknown_leaf || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_ocsp_response(*response);
    EXPECT_TRUE(store.verify(chained(*unknown_leaf, *issuer), string_view("unknown.revocation.test")));
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(store.verify(chained(*unknown_leaf, *issuer), string_view()).error, x509_verify_error::invalid_chain);
}

TEST(OCSPTest, ParsesUnsuccessfulResponseStatus) {
    const byte_t try_later[] = {0x30, 0x03, 0x0A, 0x01, 0x03};
    const optional<ocsp_response> response = ocsp_response::parse(const_byte_view(try_later, sizeof(try_later)));
    ASSERT_TRUE(response.has_value());
    EXPECT_TRUE(response->is_valid());
    EXPECT_FALSE(response->is_successful());
    EXPECT_EQ(response->status(), ocsp_response_status::try_later);
    EXPECT_TRUE(response->responses().empty());
    EXPECT_TRUE(response->certificates().empty());
    EXPECT_FALSE(response->find_status(x509_cert(), x509_cert()).has_value());

    const byte_t successful_without_bytes[] = {0x30, 0x03, 0x0A, 0x01, 0x00};
    EXPECT_FALSE(ocsp_response::parse(const_byte_view(successful_without_bytes, sizeof(successful_without_bytes)))
                         .has_value());

    const byte_t trailing[] = {0x30, 0x03, 0x0A, 0x01, 0x03, 0x00};
    EXPECT_FALSE(ocsp_response::parse(const_byte_view(trailing, sizeof(trailing))).has_value());
}

TEST(OCSPTest, StoreIgnoresInvalidHandles) {
    x509_store store;
    store.add_ocsp_response(ocsp_response());
    EXPECT_EQ(store.ocsp_response_count(), 0u);
    EXPECT_EQ(store.crl_count(), 0u);
}

TEST(OCSPTest, BuildsAndParsesNonceRequest) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_good_sha256.der");
    if (!issuer || !leaf || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    optional<ocsp_request> request = ocsp_request::create(*leaf, *issuer, digest_algorithm::sha256);
    ASSERT_TRUE(request.has_value());
    EXPECT_TRUE(request->is_valid());
    EXPECT_FALSE(request->has_nonce());
    ASSERT_EQ(request->cert_ids().size(), 1u);
    EXPECT_EQ(request->cert_ids()[0].serial_number, "3001");
    EXPECT_EQ(request->cert_ids()[0].hash_algorithm, digest_algorithm::sha256);

    const string nonce_text = "nonce-0123456789";
    EXPECT_TRUE(
            request->set_nonce(const_byte_view(reinterpret_cast<const byte_t*>(nonce_text.data()), nonce_text.size())));
    EXPECT_TRUE(request->has_nonce());
    const byte_vector der = request->der();
    ASSERT_FALSE(der.empty());

    const optional<ocsp_request> reparsed = ocsp_request::parse(const_byte_view(der.data(), der.size()));
    ASSERT_TRUE(reparsed.has_value());
    EXPECT_TRUE(reparsed->has_nonce());
    EXPECT_EQ(reparsed->nonce().size(), nonce_text.size());
    EXPECT_TRUE(same_bytes(byte_vector(reinterpret_cast<const byte_t*>(nonce_text.data()),
                                       reinterpret_cast<const byte_t*>(nonce_text.data()) + nonce_text.size()),
                           reparsed->nonce()));
    ASSERT_EQ(reparsed->cert_ids().size(), 1u);
    EXPECT_EQ(reparsed->cert_ids()[0].serial_number, "3001");

    const optional<ocsp_single_response> single = response->find_status(*leaf, *issuer);
    ASSERT_TRUE(single.has_value());
    EXPECT_EQ(reparsed->cert_ids()[0].issuer_name_hash.size(), single->cert_id.issuer_name_hash.size());
    EXPECT_EQ(reparsed->cert_ids()[0].issuer_key_hash.size(), single->cert_id.issuer_key_hash.size());
    EXPECT_TRUE(same_bytes(
            reparsed->cert_ids()[0].issuer_name_hash,
            const_byte_view(single->cert_id.issuer_name_hash.data(), single->cert_id.issuer_name_hash.size())));

    const string pem = pem_encode("OCSP REQUEST", const_byte_view(der.data(), der.size()));
    const optional<ocsp_request> from_pem = ocsp_request::parse_pem(pem.view());
    ASSERT_TRUE(from_pem.has_value());
    EXPECT_TRUE(from_pem->has_nonce());
    EXPECT_TRUE(from_pem->is_valid());
}

TEST(OCSPTest, ParsesNonceRequestFixture) {
    const optional<ocsp_request> request = fixture_request("ocsp_nonce_request.der");
    if (!request) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(request->is_valid());
    EXPECT_TRUE(request->has_nonce());
    EXPECT_FALSE(request->nonce().empty());
    ASSERT_EQ(request->cert_ids().size(), 1u);
    EXPECT_EQ(request->cert_ids()[0].serial_number, "3001");
    EXPECT_FALSE(request->der().empty());
}

TEST(OCSPTest, VerifiesNonceBinding) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_request> request = fixture_request("ocsp_nonce_request.der");
    const optional<ocsp_request> other = fixture_request("ocsp_nonce_request_other.der");
    const optional<ocsp_response> bound = fixture_ocsp("ocsp_nonce_response.der");
    const optional<ocsp_response> plain = fixture_ocsp("ocsp_good_sha256.der");
    if (!issuer || !leaf || !request || !other || !bound || !plain) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(bound->has_nonce());
    EXPECT_EQ(bound->nonce().size(), request->nonce().size());
    EXPECT_TRUE(same_bytes(byte_vector(bound->nonce().begin(), bound->nonce().end()), request->nonce()));
    EXPECT_TRUE(bound->verify_response(*request, *issuer, true));
    EXPECT_EQ(bound->verify_response(*other, *issuer, true).error, ocsp_verify_error::nonce_mismatch);

    const optional<ocsp_request> no_nonce = ocsp_request::create(*leaf, *issuer);
    ASSERT_TRUE(no_nonce.has_value());
    EXPECT_EQ(bound->verify_response(*no_nonce, *issuer, true).error, ocsp_verify_error::nonce_missing);
    EXPECT_EQ(bound->verify_response(*no_nonce, *issuer, false).error, ocsp_verify_error::nonce_mismatch);

    EXPECT_EQ(plain->verify_response(*request, *issuer, true).error, ocsp_verify_error::nonce_missing);
    EXPECT_EQ(plain->verify_response(*no_nonce, *issuer, true).error, ocsp_verify_error::nonce_missing);
    EXPECT_TRUE(plain->verify_response(*no_nonce, *issuer, false));
}

TEST(OCSPTest, VerifiesThirdPartyResponderWithTrust) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    const optional<x509_cert> responder_ca = fixture_cert("ocsp_thirdparty_ca.crt");
    const optional<x509_cert> responder = fixture_cert("ocsp_thirdparty_responder.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_thirdparty.der");
    if (!issuer || !leaf || !responder_ca || !responder || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_FALSE(response->verify_signature(*issuer));
    EXPECT_TRUE(response->verify_signature(*issuer, vector<x509_cert>{*responder_ca}));
    EXPECT_TRUE(response->verify_signature(*issuer, vector<x509_cert>{*responder}));
    EXPECT_TRUE(response->find_status(*leaf, *issuer).has_value());

    const optional<ocsp_response> no_eku = fixture_ocsp("ocsp_thirdparty_no_eku.der");
    const optional<ocsp_response> no_ku = fixture_ocsp("ocsp_thirdparty_no_ku.der");
    if (no_eku && no_ku) {
        EXPECT_FALSE(no_eku->verify_signature(*issuer, vector<x509_cert>{*responder_ca}));
        EXPECT_FALSE(no_ku->verify_signature(*issuer, vector<x509_cert>{*responder_ca}));
    }
}

TEST(OCSPTest, StoreTrustsConfiguredResponder) {
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    const optional<x509_cert> responder_ca = fixture_cert("ocsp_thirdparty_ca.crt");
    const optional<ocsp_response> response = fixture_ocsp("ocsp_thirdparty.der");
    if (!root || !issuer || !leaf || !responder_ca || !response) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    store.add_certificate(*root);
    store.add_ocsp_response(*response);
    const vector<x509_cert> chain{*leaf, *issuer};
    EXPECT_TRUE(store.verify(chain, string_view("valid.revocation.test")));
    store.set_revocation_mode(x509_revocation_mode::strict);
    EXPECT_EQ(store.verify(chain, string_view()).error, x509_verify_error::bad_signature);

    store.add_ocsp_responder_certificate(*responder_ca);
    EXPECT_EQ(store.ocsp_responder_count(), 1u);
    EXPECT_TRUE(store.verify(chain, string_view("valid.revocation.test")));
    EXPECT_TRUE(store.verify_ocsp_response_signature(*response, *issuer));

    x509_store untrusted;
    untrusted.add_certificate(*root);
    untrusted.add_ocsp_response(*response);
    EXPECT_EQ(untrusted.verify_ocsp_response_signature(*response, *issuer).error, x509_verify_error::bad_signature);
}

TEST(OCSPTest, VerifyResponseClassifiesErrors) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    if (!issuer || !leaf) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    optional<ocsp_request> request = ocsp_request::create(*leaf, *issuer);
    ASSERT_TRUE(request.has_value());

    const optional<ocsp_response> corrupted = fixture_ocsp("ocsp_badsig.der");
    const optional<ocsp_response> foreign = fixture_ocsp("ocsp_foreign_signer.der");
    if (corrupted) {
        EXPECT_EQ(corrupted->verify_response(*request, *issuer).error, ocsp_verify_error::bad_signature);
    }
    if (foreign) {
        EXPECT_EQ(foreign->verify_response(*request, *issuer).error, ocsp_verify_error::untrusted_responder);
    }
    const byte_t try_later[] = {0x30, 0x03, 0x0A, 0x01, 0x03};
    const optional<ocsp_response> unsuccessful = ocsp_response::parse(const_byte_view(try_later, sizeof(try_later)));
    ASSERT_TRUE(unsuccessful.has_value());
    EXPECT_EQ(unsuccessful->verify_response(*request, *issuer).error, ocsp_verify_error::not_successful);

    const optional<ocsp_response> plain = fixture_ocsp("ocsp_good_sha256.der");
    if (plain) {
        EXPECT_EQ(plain->verify_response(ocsp_request(), *issuer).error, ocsp_verify_error::invalid_response);
    }
}

TEST(OCSPTest, LoadsOcspResponseFile) {
    const optional<path> candidate = fixture_path("ocsp_good_sha256.der");
    if (!candidate) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    x509_store store;
    EXPECT_TRUE(store.load_ocsp_response_file(*candidate));
    EXPECT_EQ(store.ocsp_response_count(), 1u);
    EXPECT_FALSE(store.load_ocsp_response_file(path{"tests/resource/crypto/missing.der"}));
}

TEST(OCSPTest, DefaultConstructedObjectsAreSafe) {
    const ocsp_response response;
    EXPECT_FALSE(response.is_valid());
    EXPECT_FALSE(response.is_successful());
    EXPECT_TRUE(response.der().empty());
    EXPECT_TRUE(response.raw().empty());
    EXPECT_EQ(response.status(), ocsp_response_status::unknown);
    EXPECT_TRUE(response.responses().empty());
    EXPECT_TRUE(response.certificates().empty());
    EXPECT_FALSE(response.has_unknown_critical_extension());
    EXPECT_FALSE(response.has_contradictory_responses());
    EXPECT_FALSE(response.verify_signature(x509_cert()));
    EXPECT_FALSE(response.verify_signature(x509_cert(), vector<x509_cert>{}));
    EXPECT_FALSE(response.has_nonce());
    EXPECT_TRUE(response.nonce().empty());
    EXPECT_FALSE(response.find_status(x509_cert(), x509_cert()).has_value());
    const ocsp_verify_result verified = response.verify_response(ocsp_request(), x509_cert());
    EXPECT_EQ(verified.error, ocsp_verify_error::invalid_response);
    EXPECT_FALSE(static_cast<bool>(verified));

    ocsp_request request;
    EXPECT_FALSE(request.is_valid());
    EXPECT_TRUE(request.der().empty());
    EXPECT_TRUE(request.cert_ids().empty());
    EXPECT_TRUE(request.nonce().empty());
    EXPECT_FALSE(request.has_nonce());
    EXPECT_FALSE(request.set_nonce(const_byte_view{}));
    ocsp_single_response single{};
    single.this_update = system_clock::now();
    single.next_update = single.this_update + seconds(10);
    single.has_next_update = true;
    EXPECT_TRUE(single.is_time_valid(single.this_update));
    EXPECT_FALSE(single.is_time_valid(single.this_update - seconds(1)));
    EXPECT_TRUE(single.is_time_valid(single.next_update));
    EXPECT_FALSE(single.is_time_valid(single.next_update + seconds(1)));
    single.has_next_update = false;
    EXPECT_TRUE(single.is_time_valid(single.this_update + seconds(100)));
}

TEST(OCSPTest, RequestNonceAndCreateValidation) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    ASSERT_TRUE(issuer.has_value());
    ASSERT_TRUE(leaf.has_value());
    optional<ocsp_request> request = ocsp_request::create(*leaf, *issuer);
    ASSERT_TRUE(request.has_value());
    EXPECT_TRUE(request->is_valid());
    const byte_vector der = request->der();
    EXPECT_FALSE(der.empty());
    const optional<ocsp_request> reparsed = ocsp_request::parse(der.view());
    ASSERT_TRUE(reparsed.has_value());
    EXPECT_EQ(reparsed->cert_ids().size(), 1u);
    EXPECT_FALSE(reparsed->has_nonce());

    const byte_vector empty_nonce;
    const byte_vector max_nonce(64, 0x5A);
    const byte_vector too_large_nonce(65, 0x5A);
    const byte_vector tiny_nonce{0x01};
    EXPECT_FALSE(request->set_nonce(empty_nonce.view()));
    EXPECT_FALSE(request->set_nonce(too_large_nonce.view()));
    EXPECT_TRUE(request->set_nonce(tiny_nonce.view()));
    EXPECT_TRUE(request->has_nonce());
    EXPECT_EQ(request->nonce().size(), 1u);
    EXPECT_TRUE(request->set_nonce(max_nonce.view()));
    EXPECT_EQ(request->nonce().size(), 64u);
    const optional<ocsp_request> with_nonce = ocsp_request::parse(request->der().view());
    ASSERT_TRUE(with_nonce.has_value());
    EXPECT_TRUE(with_nonce->has_nonce());
    EXPECT_EQ(with_nonce->nonce().size(), 64u);

    EXPECT_TRUE(ocsp_request::parse_pem(pem_encode("OCSP REQUEST", const_byte_view(der.data(), der.size())).view())
                        .has_value());
    EXPECT_FALSE(ocsp_request::parse_pem(pem_encode("OCSP RESPONSE", const_byte_view(der.data(), der.size())).view())
                         .has_value());
    EXPECT_FALSE(ocsp_request::parse_pem(string_view("not pem")).has_value());
    EXPECT_FALSE(ocsp_request::create(x509_cert(), *issuer).has_value());
    EXPECT_FALSE(ocsp_request::create(*leaf, x509_cert()).has_value());
    EXPECT_FALSE(ocsp_request::create(*leaf, *issuer, static_cast<digest_algorithm>(99)).has_value());
}

TEST(OCSPTest, ParsesAndRejectsStructuredRequestDer) {
    const vector<byte_t> digest32(32, 0xAA);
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
    const byte_vector sha256_oid = from_hex("0609608648016503040201").value();
    const byte_vector null_value = {0x05, 0x00};
    const byte_vector alg = seq({sha256_oid, null_value});
    const byte_vector name_hash = tlv(0x04, digest32);
    const byte_vector key_hash = tlv(0x04, digest32);
    const byte_vector serial = tlv(0x02, {0x01});
    auto certid = [&](const byte_vector& algorithm, const byte_vector& name, const byte_vector& key,
                      const byte_vector& serial_value) { return seq({algorithm, name, key, serial_value}); };
    auto request_der = [&](const byte_vector& tbs) { return seq({tbs}); };
    const byte_vector valid = request_der(seq({seq({seq({certid(alg, name_hash, key_hash, serial)})})}));
    const optional<ocsp_request> parsed = ocsp_request::parse(valid.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->cert_ids().size(), 1u);
    EXPECT_EQ(parsed->cert_ids()[0].serial_number, "01");

    const byte_vector version_zero = tlv(0xA0, tlv(0x02, {0x00}));
    const byte_vector version_one = tlv(0xA0, tlv(0x02, {0x01}));
    const byte_vector requestor_name = tlv(0xA1, tlv(0x81, {0x61, 0x40, 0x62}));
    const byte_vector bad_requestor_name = tlv(0x81, {0x61});
    const byte_vector request_list = seq({seq({certid(alg, name_hash, key_hash, serial)})});
    const byte_vector nonce_oid = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x02};
    const byte_vector nonce_extension = seq({tlv(0x06, nonce_oid), tlv(0x04, tlv(0x04, {0x01, 0x02}))});
    const byte_vector extensions = seq({nonce_extension});
    const byte_vector request_extensions = tlv(0xA2, extensions);

    const optional<ocsp_request> with_fields = ocsp_request::parse(
            request_der(seq({version_zero, requestor_name, request_list, request_extensions})).view());
    ASSERT_TRUE(with_fields.has_value());
    EXPECT_TRUE(with_fields->has_nonce());
    EXPECT_EQ(with_fields->nonce().size(), 2u);

    EXPECT_FALSE(ocsp_request::parse(request_der(seq({version_one, request_list})).view()).has_value());
    EXPECT_FALSE(ocsp_request::parse(request_der(seq({tlv(0xA0, tlv(0x02, {0x00, 0x00})), request_list})).view())
                         .has_value());
    EXPECT_FALSE(
            ocsp_request::parse(request_der(seq({tlv(0xA0, tlv(0x04, {0x00})), request_list})).view()).has_value());
    EXPECT_FALSE(ocsp_request::parse(request_der(seq({bad_requestor_name, request_list})).view()).has_value());
    EXPECT_FALSE(
            ocsp_request::parse(
                    request_der(seq({tlv(0xA1, concat({tlv(0x81, {0x61}), tlv(0x81, {0x62})})), request_list})).view())
                    .has_value());
    EXPECT_FALSE(ocsp_request::parse(request_der(seq({seq({})})).view()).has_value());
    EXPECT_FALSE(ocsp_request::parse(request_der(seq({seq({tlv(0x04, {0x01})})})).view()).has_value());
    EXPECT_FALSE(ocsp_request::parse(request_der(seq({seq({seq({})})})).view()).has_value());

    EXPECT_FALSE(ocsp_request::parse(request_der(seq({seq({seq({tlv(0x04, {0x01})})})})).view()).has_value());
    const byte_vector bad_certid_length = seq({seq({seq({certid(alg, tlv(0x04, {0x01}), key_hash, serial)})})});
    EXPECT_FALSE(ocsp_request::parse(request_der(bad_certid_length).view()).has_value());
    const byte_vector zero_serial = seq({seq({seq({certid(alg, name_hash, key_hash, tlv(0x02, {0x00}))})})});
    EXPECT_FALSE(ocsp_request::parse(request_der(zero_serial).view()).has_value());
    const byte_vector negative_serial = seq({seq({seq({certid(alg, name_hash, key_hash, tlv(0x02, {0x80}))})})});
    EXPECT_FALSE(ocsp_request::parse(request_der(negative_serial).view()).has_value());
    const byte_vector bad_alg = seq({seq({seq({certid(seq({tlv(0x06, {0x2A})}), name_hash, key_hash, serial)})})});
    EXPECT_FALSE(ocsp_request::parse(request_der(bad_alg).view()).has_value());
    const byte_vector bad_certid_tag = seq({seq({seq({tlv(0x04, {0x01})})})});
    EXPECT_FALSE(ocsp_request::parse(request_der(bad_certid_tag).view()).has_value());
    const byte_vector trailing_outer = concat({valid, tlv(0x05, {})});
    EXPECT_FALSE(ocsp_request::parse(trailing_outer.view()).has_value());
    const byte_vector explicit_signature = seq({seq({seq({certid(alg, name_hash, key_hash, serial)})}), tlv(0xA0, {})});
    EXPECT_FALSE(ocsp_request::parse(explicit_signature.view()).has_value());
    EXPECT_FALSE(ocsp_request::parse(
                         request_der(seq({version_zero, requestor_name, request_list, tlv(0xA1, extensions)})).view())
                         .has_value());
    EXPECT_FALSE(
            ocsp_request::parse(
                    request_der(seq({version_zero, requestor_name, request_list, tlv(0xA2, tlv(0xA0, {}))})).view())
                    .has_value());
}

TEST(OCSPTest, ParsesMinimalResponseVariantsAndRejectsEnvelopeErrors) {
    const byte_vector alg = ocsp_algorithm();
    const byte_vector name = ocsp_seq({});
    const byte_vector certid = ocsp_valid_cert_id();
    const byte_vector good_single = ocsp_seq({certid, ocsp_tlv(0x80, {}), ocsp_gen_time()});
    const byte_vector responses = ocsp_seq({good_single});
    const byte_vector responder = ocsp_responder_name(name);
    const byte_vector tbs = ocsp_default_tbs(responder, responses);
    const byte_vector basic = ocsp_basic(tbs, alg, ocsp_default_signature());
    const byte_vector valid = ocsp_envelope(basic);
    const optional<ocsp_response> parsed = ocsp_response::parse(valid.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(parsed->is_valid());
    EXPECT_TRUE(parsed->is_successful());
    EXPECT_EQ(parsed->status(), ocsp_response_status::successful);
    EXPECT_EQ(parsed->responder_id_type(), ocsp_responder_id_type::by_name);
    EXPECT_EQ(parsed->responder_name().size(), name.size());
    EXPECT_EQ(parsed->responses().size(), 1u);
    EXPECT_EQ(parsed->responses()[0].status, ocsp_certificate_status::good);
    EXPECT_TRUE(parsed->certificates().empty());
    EXPECT_FALSE(parsed->has_nonce());
    EXPECT_FALSE(parsed->has_unknown_critical_extension());

    const byte_vector version_tbs =
            ocsp_seq({ocsp_tlv(0xA0, ocsp_integer({0x00})), responder, ocsp_gen_time(), responses});
    EXPECT_TRUE(ocsp_response::parse(ocsp_envelope(ocsp_basic(version_tbs, alg, ocsp_default_signature())).view())
                        .has_value());

    const byte_vector key_hash(20, 0x11);
    const byte_vector by_key_tbs = ocsp_seq({ocsp_tlv(0xA2, ocsp_octet(key_hash)), ocsp_gen_time(), responses});
    const optional<ocsp_response> by_key =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(by_key_tbs, alg, ocsp_default_signature())).view());
    ASSERT_TRUE(by_key.has_value());
    EXPECT_EQ(by_key->responder_id_type(), ocsp_responder_id_type::by_key);
    EXPECT_EQ(by_key->responder_key_hash().size(), 20u);

    const byte_vector empty_responses_tbs = ocsp_seq({responder, ocsp_gen_time(), ocsp_seq({})});
    const optional<ocsp_response> empty_responses =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(empty_responses_tbs, alg, ocsp_default_signature())).view());
    ASSERT_TRUE(empty_responses.has_value());
    EXPECT_TRUE(empty_responses->responses().empty());

    const byte_vector revoked_entry =
            ocsp_tlv(0xA1, ocsp_concat({ocsp_gen_time(), ocsp_tlv(0xA0, ocsp_tlv(0x0A, {0x01}))}));
    const byte_vector revoked_tbs =
            ocsp_default_tbs(responder, ocsp_seq({ocsp_seq({certid, revoked_entry, ocsp_gen_time()})}));
    const optional<ocsp_response> revoked =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(revoked_tbs, alg, ocsp_default_signature())).view());
    ASSERT_TRUE(revoked.has_value());
    ASSERT_EQ(revoked->responses().size(), 1u);
    EXPECT_EQ(revoked->responses()[0].status, ocsp_certificate_status::revoked);
    EXPECT_TRUE(revoked->responses()[0].has_revocation_reason);
    EXPECT_EQ(revoked->responses()[0].revocation_reason, 1u);

    const byte_vector unknown_tbs =
            ocsp_default_tbs(responder, ocsp_seq({ocsp_seq({certid, ocsp_tlv(0x82, {}), ocsp_gen_time()})}));
    const optional<ocsp_response> unknown =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(unknown_tbs, alg, ocsp_default_signature())).view());
    ASSERT_TRUE(unknown.has_value());
    EXPECT_EQ(unknown->responses()[0].status, ocsp_certificate_status::unknown);

    EXPECT_FALSE(ocsp_response::parse(const_byte_view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_tlv(0x04, {}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_concat({valid, ocsp_tlv(0x05, {})}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x02, {0x00})}).view()).has_value());
    const byte_vector response_bytes = ocsp_response_bytes(basic);
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00, 0x00}), response_bytes}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x07}), response_bytes}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x03}), response_bytes}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x03}), ocsp_tlv(0x05, {}), ocsp_tlv(0x05, {})}).view())
                         .has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00})}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00}), ocsp_seq({})}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00}), ocsp_tlv(0xA1, {})}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00}), ocsp_tlv(0x80, {})}).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00}), ocsp_tlv(0xA0, ocsp_tlv(0x04, {}))}).view())
                         .has_value());
    const byte_vector bytes_seq = ocsp_seq({ocsp_oid("06092b0601050507300101"), ocsp_octet(basic)});
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00}),
                                                ocsp_tlv(0xA0, ocsp_concat({bytes_seq, ocsp_tlv(0x05, {})}))})
                                              .view())
                         .has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00}),
                                                ocsp_tlv(0xA0, ocsp_seq({ocsp_oid("06032a0304"), ocsp_octet(basic)}))})
                                              .view())
                         .has_value());
    const byte_vector basic_oid = ocsp_oid("06092b0601050507300101");
    EXPECT_FALSE(ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x00}), ocsp_tlv(0xA0, ocsp_seq({basic_oid}))}).view())
                         .has_value());
    EXPECT_FALSE(ocsp_response::parse(
                         ocsp_seq({ocsp_tlv(0x0A, {0x00}), ocsp_tlv(0xA0, ocsp_seq({basic_oid, ocsp_tlv(0x05, {})}))})
                                 .view())
                         .has_value());
    EXPECT_FALSE(ocsp_response::parse(
                         ocsp_seq({ocsp_tlv(0x0A, {0x00}),
                                   ocsp_tlv(0xA0, ocsp_seq({basic_oid, ocsp_octet(basic), ocsp_tlv(0x05, {})}))})
                                 .view())
                         .has_value());
}

TEST(OCSPTest, RejectsMalformedBasicResponseAndCertificates) {
    const byte_vector alg = ocsp_algorithm();
    const byte_vector tbs = ocsp_default_tbs(ocsp_responder_name(ocsp_seq({})), ocsp_seq({ocsp_good_single()}));
    const byte_vector sig = ocsp_default_signature();
    const byte_vector basic = ocsp_basic(tbs, alg, sig);
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_tlv(0x04, {})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_concat({basic, ocsp_tlv(0x05, {})})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({ocsp_tlv(0x04, {})})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, ocsp_tlv(0x04, {})})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg, ocsp_tlv(0x04, {})})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg, ocsp_tlv(0x03, {})})).view()).has_value());
    EXPECT_FALSE(
            ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg, ocsp_tlv(0x03, {0x01, 0x02})})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0x05, {})})).view()).has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0x80, {})})).view()).has_value());
    EXPECT_FALSE(
            ocsp_response::parse(
                    ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0xA0, ocsp_seq({})), ocsp_tlv(0x05, {})})).view())
                    .has_value());
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0xA0, {})})).view()).has_value());
    EXPECT_FALSE(
            ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0xA0, ocsp_tlv(0x04, {}))})).view())
                    .has_value());
    EXPECT_FALSE(
            ocsp_response::parse(
                    ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0xA0, ocsp_seq({ocsp_tlv(0x04, {})}))})).view())
                    .has_value());
    EXPECT_FALSE(
            ocsp_response::parse(
                    ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0xA0, ocsp_seq({ocsp_tlv(0x30, {})}))})).view())
                    .has_value());
    const optional<x509_cert> certificate = fixture_cert("revocation_intermediate.crt");
    ASSERT_TRUE(certificate.has_value());
    const byte_vector cert_der = certificate->der();
    const byte_vector with_certs = ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0xA0, ocsp_seq({cert_der}))}));
    const optional<ocsp_response> parsed = ocsp_response::parse(with_certs.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->certificates().size(), 1u);
    const optional<ocsp_response> empty_certs =
            ocsp_response::parse(ocsp_envelope(ocsp_seq({tbs, alg, sig, ocsp_tlv(0xA0, ocsp_seq({}))})).view());
    ASSERT_TRUE(empty_certs.has_value());
    EXPECT_TRUE(empty_certs->certificates().empty());
}

TEST(OCSPTest, RejectsMalformedOcspTbsHeader) {
    const byte_vector alg = ocsp_algorithm();
    const byte_vector responder = ocsp_responder_name(ocsp_seq({}));
    const byte_vector responses = ocsp_seq({ocsp_good_single()});
    auto parsed = [&](const byte_vector& tbs) {
        return ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs, alg, ocsp_default_signature())).view()).has_value();
    };
    EXPECT_FALSE(parsed(ocsp_seq({})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA0, {}), responder, ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA0, ocsp_tlv(0x04, {0x00})), responder, ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA0, ocsp_integer({0x00, 0x00})), responder, ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA0, ocsp_integer({0x01})), responder, ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA0, ocsp_concat({ocsp_integer({0x00}), ocsp_tlv(0x05, {})})), responder,
                                  ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0x80, ocsp_integer({0x00})), responder, ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA0, ocsp_integer({0x00}))})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_seq({}), ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0x82, {0x01}), ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA3, {}), ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA2, {}), ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA2, ocsp_tlv(0x05, {})), ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0xA2, ocsp_concat({ocsp_octet(byte_vector(20, 1)), ocsp_tlv(0x05, {})})),
                                  ocsp_gen_time(), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({responder})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_tlv(0x17, ocsp_ascii("261130000000Z")), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time_text("bad"), responses})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time()})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), ocsp_tlv(0x04, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), ocsp_seq({ocsp_tlv(0x04, {})})})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), responses, ocsp_tlv(0xA2, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), responses, ocsp_seq({})})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), responses, ocsp_tlv(0x81, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), responses, ocsp_tlv(0xA1, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), responses, ocsp_tlv(0xA1, ocsp_tlv(0x04, {}))})));
    const byte_vector nonce_oid = ocsp_oid("06092b0601050507300102");
    const byte_vector nonce_ext = ocsp_extension_tlv(nonce_oid, ocsp_octet(ocsp_ascii("abc")), false);
    const byte_vector valid_ext = ocsp_tlv(0xA1, ocsp_seq({nonce_ext}));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), responses, valid_ext, ocsp_tlv(0x05, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), responses,
                                  ocsp_tlv(0xA1, ocsp_concat({ocsp_seq({nonce_ext}), ocsp_tlv(0x05, {})}))})));
    const optional<ocsp_response> with_nonce =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(ocsp_seq({responder, ocsp_gen_time(), responses, valid_ext}),
                                                          alg, ocsp_default_signature()))
                                         .view());
    ASSERT_TRUE(with_nonce.has_value());
    EXPECT_TRUE(with_nonce->has_nonce());
    EXPECT_EQ(with_nonce->nonce().size(), 3u);
    const byte_vector critical_ext = ocsp_extension_tlv(ocsp_oid("06032a0304"), ocsp_tlv(0x05, {}), true);
    const optional<ocsp_response> with_critical =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(ocsp_seq({responder, ocsp_gen_time(), responses,
                                                                    ocsp_tlv(0xA1, ocsp_seq({critical_ext}))}),
                                                          alg, ocsp_default_signature()))
                                         .view());
    ASSERT_TRUE(with_critical.has_value());
    EXPECT_TRUE(with_critical->has_unknown_critical_extension());
    EXPECT_FALSE(
            parsed(ocsp_seq({responder, ocsp_gen_time(), responses,
                             ocsp_tlv(0xA1, ocsp_seq({ocsp_extension_tlv(nonce_oid, ocsp_tlv(0x05, {}), false)}))})));
    EXPECT_FALSE(parsed(
            ocsp_seq({responder, ocsp_gen_time(), responses,
                      ocsp_tlv(0xA1, ocsp_seq({ocsp_extension_tlv(nonce_oid, ocsp_octet(byte_vector()), false)}))})));
    EXPECT_FALSE(parsed(ocsp_seq(
            {responder, ocsp_gen_time(), responses,
             ocsp_tlv(0xA1,
                      ocsp_seq({ocsp_extension_tlv(
                              nonce_oid, ocsp_concat({ocsp_octet(ocsp_ascii("ab")), ocsp_tlv(0x05, {})}), false)}))})));
    const byte_vector ext_oid = ocsp_oid("06032a0304");
    const byte_vector ext_octet = ocsp_octet(ocsp_tlv(0x05, {}));
    auto with_extension = [&](const byte_vector& extension) {
        return parsed(ocsp_seq({responder, ocsp_gen_time(), responses, ocsp_tlv(0xA1, ocsp_seq({extension}))}));
    };
    EXPECT_FALSE(with_extension(ocsp_tlv(0x04, {})));
    EXPECT_FALSE(with_extension(ocsp_seq({ocsp_tlv(0x04, {})})));
    EXPECT_FALSE(with_extension(ocsp_seq({ext_oid})));
    EXPECT_FALSE(with_extension(ocsp_seq({ext_oid, ocsp_tlv(0x01, {0x01, 0x02}), ext_octet})));
    EXPECT_FALSE(with_extension(ocsp_seq({ext_oid, ocsp_tlv(0x01, {0xFF})})));
    EXPECT_FALSE(with_extension(ocsp_seq({ext_oid, ocsp_tlv(0x02, {0x01})})));
    EXPECT_FALSE(with_extension(ocsp_seq({ext_oid, ext_octet, ocsp_tlv(0x05, {})})));
    const byte_vector duplicate_ext = ocsp_extension_tlv(ext_oid, ocsp_tlv(0x05, {}), false);
    EXPECT_FALSE(parsed(ocsp_seq(
            {responder, ocsp_gen_time(), responses, ocsp_tlv(0xA1, ocsp_seq({duplicate_ext, duplicate_ext}))})));
    EXPECT_FALSE(parsed(ocsp_seq({responder, ocsp_gen_time(), responses, ocsp_tlv(0xA1, ocsp_tlv(0x04, {}))})));
}

TEST(OCSPTest, RejectsMalformedOcspSingleResponses) {
    const byte_vector alg = ocsp_algorithm();
    const byte_vector responder = ocsp_responder_name(ocsp_seq({}));
    const byte_vector certid = ocsp_valid_cert_id();
    const byte_vector good = ocsp_tlv(0x80, {});
    auto parsed = [&](const byte_vector& single) {
        const byte_vector tbs = ocsp_default_tbs(responder, ocsp_seq({single}));
        return ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs, alg, ocsp_default_signature())).view()).has_value();
    };
    auto parsed_responses = [&](const byte_vector& responses) {
        const byte_vector tbs = ocsp_default_tbs(responder, responses);
        return ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs, alg, ocsp_default_signature())).view()).has_value();
    };
    EXPECT_FALSE(parsed_responses(ocsp_seq({ocsp_tlv(0x04, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0x04, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0x05, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0xA0, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0x80, {0x00})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0xA2, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0x82, {0x00})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0x81, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0xA1, {}), ocsp_gen_time()})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0xA1, ocsp_tlv(0x04, {})), ocsp_gen_time()})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0xA1, ocsp_gen_time_text("bad")), ocsp_gen_time()})));
    EXPECT_FALSE(parsed(
            ocsp_seq({certid, ocsp_tlv(0xA1, ocsp_concat({ocsp_gen_time(), ocsp_tlv(0x05, {})})), ocsp_gen_time()})));
    auto revoked = [&](const byte_vector& extra) {
        return parsed(ocsp_seq({certid, ocsp_tlv(0xA1, ocsp_concat({ocsp_gen_time(), extra})), ocsp_gen_time()}));
    };
    EXPECT_FALSE(revoked(ocsp_tlv(0xA0, {})));
    EXPECT_FALSE(revoked(ocsp_tlv(0xA0, ocsp_tlv(0x02, {0x01}))));
    EXPECT_FALSE(revoked(ocsp_tlv(0xA0, ocsp_tlv(0x0A, {0x01, 0x02}))));
    EXPECT_FALSE(revoked(ocsp_tlv(0xA0, ocsp_tlv(0x0A, {0x0B}))));
    EXPECT_FALSE(revoked(ocsp_tlv(0xA0, ocsp_concat({ocsp_tlv(0x0A, {0x01}), ocsp_tlv(0x05, {})}))));
    EXPECT_FALSE(revoked(ocsp_tlv(0xA0, ocsp_concat({ocsp_tlv(0x0A, {0x01}), ocsp_tlv(0x05, {})}))));
    EXPECT_FALSE(revoked(ocsp_tlv(0xA1, {})));
    EXPECT_FALSE(revoked(ocsp_tlv(0x05, {})));
    EXPECT_FALSE(revoked(ocsp_tlv(0x80, {})));
    EXPECT_FALSE(revoked(ocsp_concat({ocsp_tlv(0xA0, ocsp_tlv(0x0A, {0x01})), ocsp_tlv(0x05, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, ocsp_tlv(0x83, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, good})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, good, ocsp_tlv(0x17, ocsp_ascii("261130000000Z"))})));
    auto with_next = [&](const byte_vector& next_element) {
        return parsed(ocsp_seq({certid, good, ocsp_gen_time(), next_element}));
    };
    EXPECT_FALSE(with_next(ocsp_tlv(0x80, {})));
    EXPECT_FALSE(with_next(ocsp_tlv(0xA0, {})));
    EXPECT_FALSE(with_next(ocsp_tlv(0xA0, ocsp_gen_time_text("bad"))));
    EXPECT_FALSE(with_next(ocsp_tlv(0xA0, ocsp_concat({ocsp_gen_time(), ocsp_tlv(0x05, {})}))));
    EXPECT_FALSE(with_next(ocsp_tlv(0xA0, ocsp_gen_time_text("20250130000000Z"))));
    const optional<ocsp_response> next_ok = ocsp_response::parse(
            ocsp_envelope(
                    ocsp_basic(ocsp_default_tbs(
                                       responder,
                                       ocsp_seq({ocsp_seq({certid, good, ocsp_gen_time(),
                                                           ocsp_tlv(0xA0, ocsp_gen_time_text("20261230000000Z"))})})),
                               alg, ocsp_default_signature()))
                    .view());
    ASSERT_TRUE(next_ok.has_value());
    EXPECT_TRUE(next_ok->responses()[0].has_next_update);
    const byte_vector single_ext_oid = ocsp_oid("06032a0304");
    const byte_vector single_ext = ocsp_extension_tlv(single_ext_oid, ocsp_tlv(0x05, {}), true);
    const byte_vector single_extensions = ocsp_tlv(0xA1, ocsp_seq({single_ext}));
    const optional<ocsp_response> with_single_ext = ocsp_response::parse(
            ocsp_envelope(ocsp_basic(ocsp_default_tbs(responder, ocsp_seq({ocsp_seq({certid, good, ocsp_gen_time(),
                                                                                     single_extensions})})),
                                     alg, ocsp_default_signature()))
                    .view());
    ASSERT_TRUE(with_single_ext.has_value());
    EXPECT_TRUE(with_single_ext->has_unknown_critical_extension());
    EXPECT_FALSE(parsed(ocsp_seq({certid, good, ocsp_gen_time(), ocsp_tlv(0x81, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, good, ocsp_gen_time(), ocsp_tlv(0xA1, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, good, ocsp_gen_time(), ocsp_tlv(0xA1, ocsp_tlv(0x04, {}))})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, good, ocsp_gen_time(), single_extensions, ocsp_tlv(0x05, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({certid, good, ocsp_gen_time(), ocsp_tlv(0x05, {})})));
}

TEST(OCSPTest, RejectsMalformedOcspCertIds) {
    const byte_vector alg = ocsp_algorithm();
    const byte_vector name_hash = ocsp_digest(0xAA);
    const byte_vector key_hash = ocsp_digest(0xBB);
    const byte_vector serial = ocsp_integer({0x01});
    const byte_vector responder = ocsp_responder_name(ocsp_seq({}));
    auto parsed_certid = [&](const byte_vector& certid) {
        const byte_vector single = ocsp_seq({certid, ocsp_tlv(0x80, {}), ocsp_gen_time()});
        const byte_vector tbs = ocsp_default_tbs(responder, ocsp_seq({single}));
        return ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs, alg, ocsp_default_signature())).view()).has_value();
    };
    EXPECT_FALSE(parsed_certid(ocsp_seq({})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({ocsp_tlv(0x04, {})})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, ocsp_tlv(0x02, {0x01})})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, name_hash})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, name_hash, ocsp_tlv(0x02, {0x01})})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, name_hash, key_hash})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, name_hash, key_hash, ocsp_tlv(0x04, {0x01})})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, name_hash, key_hash, ocsp_tlv(0x02, {})})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, name_hash, key_hash, ocsp_tlv(0x02, {0x80})})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, name_hash, key_hash, serial, ocsp_tlv(0x05, {})})));
    EXPECT_FALSE(parsed_certid(
            ocsp_seq({ocsp_seq({ocsp_oid("06032a0304"), ocsp_tlv(0x05, {})}), name_hash, key_hash, serial})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, ocsp_digest(0xAA), ocsp_octet(byte_vector(20, 0xBB)), serial})));
    EXPECT_FALSE(parsed_certid(ocsp_seq({alg, ocsp_octet(byte_vector(20, 0xAA)), key_hash, serial})));
    EXPECT_TRUE(parsed_certid(ocsp_seq({alg, name_hash, key_hash, serial})));
}

TEST(OCSPTest, CoversContradictoryResponsesAndStatusGuards) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    ASSERT_TRUE(issuer.has_value());
    ASSERT_TRUE(leaf.has_value());
    const byte_vector alg = ocsp_algorithm();
    const byte_vector good = ocsp_tlv(0x80, {});
    const byte_vector unknown = ocsp_tlv(0x82, {});
    const byte_vector certid_a = ocsp_valid_cert_id();
    const byte_vector certid_b = ocsp_build_cert_id(alg, ocsp_digest(0xAA), ocsp_digest(0xBB), ocsp_integer({0x02}));
    const byte_vector certid_c = ocsp_build_cert_id(alg, ocsp_digest(0xCC), ocsp_digest(0xBB), ocsp_integer({0x01}));
    const byte_vector certid_d = ocsp_build_cert_id(alg, ocsp_digest(0xAA), ocsp_digest(0xDD), ocsp_integer({0x01}));
    const byte_vector sha1_alg = ocsp_seq({ocsp_oid("06052b0e03021a"), ocsp_tlv(0x05, {})});
    const byte_vector certid_e = ocsp_build_cert_id(sha1_alg, ocsp_octet(byte_vector(20, 0xAA)),
                                                    ocsp_octet(byte_vector(20, 0xBB)), ocsp_integer({0x01}));
    auto with_singles = [&](const vector<byte_vector>& singles) {
        const byte_vector tbs = ocsp_default_tbs(ocsp_responder_name(ocsp_seq({})), ocsp_seq(singles));
        return ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs, alg, ocsp_default_signature())).view());
    };
    auto single_with = [&](const byte_vector& certid, const byte_vector& status) {
        return ocsp_seq({certid, status, ocsp_gen_time()});
    };
    const optional<ocsp_response> contradictory =
            with_singles({single_with(certid_a, good), single_with(certid_a, unknown)});
    ASSERT_TRUE(contradictory.has_value());
    EXPECT_TRUE(contradictory->has_contradictory_responses());
    EXPECT_FALSE(contradictory->find_status(*leaf, *issuer).has_value());
    const optional<ocsp_response> same_status =
            with_singles({single_with(certid_a, good), single_with(certid_a, good)});
    ASSERT_TRUE(same_status.has_value());
    EXPECT_FALSE(same_status->has_contradictory_responses());
    const optional<ocsp_response> different_serial =
            with_singles({single_with(certid_a, good), single_with(certid_b, unknown)});
    ASSERT_TRUE(different_serial.has_value());
    EXPECT_FALSE(different_serial->has_contradictory_responses());
    const optional<ocsp_response> different_name =
            with_singles({single_with(certid_a, good), single_with(certid_c, unknown)});
    ASSERT_TRUE(different_name.has_value());
    EXPECT_FALSE(different_name->has_contradictory_responses());
    const optional<ocsp_response> different_key =
            with_singles({single_with(certid_a, good), single_with(certid_d, unknown)});
    ASSERT_TRUE(different_key.has_value());
    EXPECT_FALSE(different_key->has_contradictory_responses());
    const optional<ocsp_response> different_alg =
            with_singles({single_with(certid_a, good), single_with(certid_e, unknown)});
    ASSERT_TRUE(different_alg.has_value());
    EXPECT_FALSE(different_alg->has_contradictory_responses());

    const optional<ocsp_response> unsuccessful = ocsp_response::parse(ocsp_seq({ocsp_tlv(0x0A, {0x03})}).view());
    ASSERT_TRUE(unsuccessful.has_value());
    EXPECT_FALSE(unsuccessful->is_successful());
    EXPECT_FALSE(unsuccessful->find_status(*leaf, *issuer).has_value());
    EXPECT_FALSE(unsuccessful->verify_signature(*issuer));
    EXPECT_FALSE(unsuccessful->verify_signature(*issuer, vector<x509_cert>{}));

    const optional<ocsp_response> good_response = with_singles({single_with(certid_a, good)});
    ASSERT_TRUE(good_response.has_value());
    EXPECT_FALSE(good_response->find_status(x509_cert(), *issuer).has_value());
    EXPECT_FALSE(good_response->find_status(*leaf, x509_cert()).has_value());
    EXPECT_FALSE(good_response->verify_signature(x509_cert()));
    EXPECT_FALSE(good_response->verify_signature(*issuer));
    EXPECT_FALSE(good_response->verify_signature(*issuer, vector<x509_cert>{}));
    EXPECT_FALSE(static_cast<bool>(good_response->verify_response(ocsp_request(), *issuer)));
}

TEST(OCSPTest, CoversOcspResponderAuthorizationAndTrustBranches) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    ASSERT_TRUE(issuer.has_value());
    const byte_vector issuer_name = ocsp_directory_name("Synthetic Issuer CA");
    const byte_vector responder_name = ocsp_directory_name("Synthetic Responder");
    const byte_vector synthetic_issuer_der =
            ocsp_synthetic_certificate(issuer_name, issuer_name, {}, {0x01}, "200101000000Z", "491231235959Z");
    const optional<x509_cert> synthetic_issuer = x509_cert::parse(synthetic_issuer_der.view());
    ASSERT_TRUE(synthetic_issuer.has_value());
    auto synthetic_response = [&](const vector<byte_vector>& responder_exts, const char* not_before,
                                  const char* not_after, const byte_vector& responder_id_name) {
        const byte_vector responder_cert =
                ocsp_synthetic_certificate(issuer_name, responder_name, responder_exts, {0x02}, not_before, not_after);
        const byte_vector tbs =
                ocsp_default_tbs(ocsp_responder_name(responder_id_name), ocsp_seq({ocsp_good_single()}));
        const byte_vector basic =
                ocsp_basic(tbs, ocsp_algorithm(), ocsp_default_signature(), ocsp_tlv(0xA0, ocsp_seq({responder_cert})));
        return ocsp_response::parse(ocsp_envelope(basic).view());
    };
    const vector<byte_vector> valid_exts = ocsp_responder_extensions(true, true, false);
    const optional<ocsp_response> unknown_critical = synthetic_response(
            ocsp_responder_extensions(true, true, true), "200101000000Z", "491231235959Z", responder_name);
    ASSERT_TRUE(unknown_critical.has_value());
    EXPECT_FALSE(unknown_critical->verify_signature(*synthetic_issuer));
    EXPECT_FALSE(unknown_critical->verify_signature(*synthetic_issuer, vector<x509_cert>{}));

    const optional<ocsp_response> expired =
            synthetic_response(valid_exts, "200101000000Z", "210101000000Z", responder_name);
    ASSERT_TRUE(expired.has_value());
    EXPECT_FALSE(expired->verify_signature(*synthetic_issuer));
    EXPECT_FALSE(expired->verify_signature(*synthetic_issuer, vector<x509_cert>{}));

    const optional<ocsp_response> missing_ku = synthetic_response(ocsp_responder_extensions(true, false, false),
                                                                  "200101000000Z", "491231235959Z", responder_name);
    ASSERT_TRUE(missing_ku.has_value());
    EXPECT_FALSE(missing_ku->verify_signature(*synthetic_issuer));
    const optional<ocsp_response> missing_eku = synthetic_response(ocsp_responder_extensions(false, true, false),
                                                                   "200101000000Z", "491231235959Z", responder_name);
    ASSERT_TRUE(missing_eku.has_value());
    EXPECT_FALSE(missing_eku->verify_signature(*synthetic_issuer));

    const optional<ocsp_response> invalid_key =
            synthetic_response(valid_exts, "200101000000Z", "491231235959Z", responder_name);
    ASSERT_TRUE(invalid_key.has_value());
    EXPECT_FALSE(invalid_key->verify_signature(*synthetic_issuer));
    EXPECT_FALSE(invalid_key->verify_signature(*synthetic_issuer, vector<x509_cert>{}));

    const optional<ocsp_response> mismatched_id =
            synthetic_response(valid_exts, "200101000000Z", "491231235959Z", ocsp_directory_name("Other OCSP Name"));
    ASSERT_TRUE(mismatched_id.has_value());
    EXPECT_FALSE(mismatched_id->verify_signature(*synthetic_issuer));
    EXPECT_FALSE(mismatched_id->verify_signature(*synthetic_issuer, vector<x509_cert>{}));

    const optional<x509_cert> responder = fixture_cert("ocsp_thirdparty_responder.crt");
    const optional<x509_cert> responder_ca = fixture_cert("ocsp_thirdparty_ca.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    const optional<ocsp_response> thirdparty = fixture_ocsp("ocsp_thirdparty.der");
    ASSERT_TRUE(responder.has_value());
    ASSERT_TRUE(responder_ca.has_value());
    ASSERT_TRUE(leaf.has_value());
    ASSERT_TRUE(thirdparty.has_value());
    const byte_vector responder_der = responder->der();
    const byte_vector ca_der = responder_ca->der();
    auto replace_certificates = [&](const string_view name,
                                    const vector<byte_vector>& certificates) -> optional<byte_vector> {
        const optional<byte_vector> data = fixture_bytes(name);
        if (!data) {
            return none;
        }
        der_reader reader(data->view());
        asn1_element top;
        asn1_element status_element;
        asn1_element response_bytes;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top) || !reader.next(status_element) ||
            !reader.next(response_bytes)) {
            return none;
        }
        der_reader bytes_reader(response_bytes.raw);
        asn1_element context;
        asn1_element sequence_element;
        if (!bytes_reader.next(context) || !bytes_reader.enter(context) || !bytes_reader.next(sequence_element)) {
            return none;
        }
        der_reader sequence_reader(sequence_element.raw);
        asn1_element seq;
        asn1_element type_element;
        asn1_element octet;
        if (!sequence_reader.next(seq) || !sequence_reader.enter(seq) || !sequence_reader.next(type_element) ||
            !sequence_reader.next(octet)) {
            return none;
        }
        der_reader basic_reader(octet.value);
        asn1_element basic;
        asn1_element tbs;
        asn1_element algorithm_element;
        asn1_element signature_element;
        if (!basic_reader.next(basic) || !basic_reader.enter(basic) || !basic_reader.next(tbs) ||
            !basic_reader.next(algorithm_element) || !basic_reader.next(signature_element)) {
            return none;
        }
        vector<byte_vector> parts{tbs.raw, algorithm_element.raw, signature_element.raw};
        if (!certificates.empty()) {
            parts.push_back(ocsp_tlv(0xA0, ocsp_seq(certificates)));
        }
        const byte_vector basic_der = ocsp_seq(parts);
        const byte_vector new_bytes = ocsp_tlv(0xA0, ocsp_seq({type_element.raw, ocsp_octet(basic_der)}));
        return ocsp_seq({status_element.raw, new_bytes});
    };
    const optional<byte_vector> chain_der = replace_certificates("ocsp_thirdparty.der", {responder_der, ca_der});
    ASSERT_TRUE(chain_der.has_value());
    const optional<ocsp_response> chain_response = ocsp_response::parse(chain_der->view());
    ASSERT_TRUE(chain_response.has_value());
    EXPECT_FALSE(chain_response->verify_signature(*issuer));
    EXPECT_FALSE(chain_response->verify_signature(*issuer, vector<x509_cert>{}));
    EXPECT_TRUE(chain_response->verify_signature(*issuer, vector<x509_cert>{*responder_ca}));
    EXPECT_TRUE(chain_response->verify_signature(*issuer, vector<x509_cert>{*responder}));
    const optional<byte_vector> no_certs_der = replace_certificates("ocsp_thirdparty.der", {});
    ASSERT_TRUE(no_certs_der.has_value());
    const optional<ocsp_response> no_certs = ocsp_response::parse(no_certs_der->view());
    ASSERT_TRUE(no_certs.has_value());
    EXPECT_FALSE(no_certs->verify_signature(*issuer));
    EXPECT_FALSE(no_certs->verify_signature(*issuer, vector<x509_cert>{*responder_ca}));

    const optional<ocsp_request> request = ocsp_request::create(*leaf, *issuer);
    ASSERT_TRUE(request.has_value());
    const ocsp_verify_result trusted_ok =
            thirdparty->verify_response(*request, *issuer, vector<x509_cert>{*responder_ca}, false);
    EXPECT_TRUE(static_cast<bool>(trusted_ok));
    const ocsp_verify_result trusted_bad =
            thirdparty->verify_response(*request, *issuer, vector<x509_cert>{*issuer}, false);
    EXPECT_EQ(trusted_bad.error, ocsp_verify_error::untrusted_responder);

    const optional<ocsp_response> good = fixture_ocsp("ocsp_good_sha256.der");
    ASSERT_TRUE(good.has_value());
    EXPECT_TRUE(good->verify_signature(*issuer, vector<x509_cert>{}));
    const byte_vector bad_alg = ocsp_seq({ocsp_oid("06032a0304"), ocsp_tlv(0x05, {})});
    const byte_vector bad_alg_tbs = ocsp_default_tbs(ocsp_responder_name(ocsp_seq({})), ocsp_seq({ocsp_good_single()}));
    const optional<ocsp_response> bad_algorithm =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(bad_alg_tbs, bad_alg, ocsp_default_signature())).view());
    ASSERT_TRUE(bad_algorithm.has_value());
    EXPECT_FALSE(bad_algorithm->verify_signature(*issuer));
    EXPECT_FALSE(bad_algorithm->verify_signature(*issuer, vector<x509_cert>{}));
    EXPECT_EQ(bad_algorithm->verify_response(*request, *issuer).error, ocsp_verify_error::bad_signature);
}

TEST(OCSPTest, CoversOcspRequestParserAndEncodingBranches) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    ASSERT_TRUE(issuer.has_value());
    ASSERT_TRUE(leaf.has_value());
    const byte_vector alg = ocsp_algorithm();
    const byte_vector certid = ocsp_valid_cert_id();
    const byte_vector request_list = ocsp_seq({ocsp_seq({certid})});
    const byte_vector version_ok = ocsp_tlv(0xA0, ocsp_integer({0x00}));
    const byte_vector requestor_name = ocsp_tlv(0xA1, ocsp_tlv(0x81, {0x61}));
    auto request_der = [&](const vector<byte_vector>& tbs_parts) { return ocsp_seq({ocsp_seq(tbs_parts)}); };
    auto parsed = [&](const byte_vector& der) { return ocsp_request::parse(der.view()).has_value(); };
    EXPECT_FALSE(parsed(ocsp_tlv(0x04, {})));
    EXPECT_FALSE(parsed(ocsp_seq({})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_tlv(0x04, {})})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_seq({}), ocsp_tlv(0x05, {})})));
    EXPECT_FALSE(parsed(request_der({})));
    EXPECT_FALSE(parsed(ocsp_seq({ocsp_seq({ocsp_tlv(0xA0, {})})})));
    auto with_version = [&](const byte_vector& version) { return parsed(request_der({version, request_list})); };
    EXPECT_FALSE(with_version(ocsp_tlv(0xA0, {})));
    EXPECT_FALSE(with_version(ocsp_tlv(0xA0, ocsp_tlv(0x04, {0x00}))));
    EXPECT_FALSE(with_version(ocsp_tlv(0xA0, ocsp_integer({0x01}))));
    EXPECT_FALSE(with_version(ocsp_tlv(0xA0, ocsp_integer({0x00, 0x00}))));
    EXPECT_FALSE(with_version(ocsp_tlv(0xA0, ocsp_concat({ocsp_integer({0x00}), ocsp_tlv(0x05, {})}))));
    EXPECT_FALSE(with_version(ocsp_tlv(0x80, ocsp_integer({0x00}))));
    EXPECT_FALSE(parsed(request_der({ocsp_tlv(0xA0, ocsp_integer({0x00}))})));
    const optional<ocsp_request> with_headers =
            ocsp_request::parse(request_der({version_ok, requestor_name, request_list}).view());
    ASSERT_TRUE(with_headers.has_value());
    EXPECT_EQ(with_headers->cert_ids().size(), 1u);
    auto with_name = [&](const byte_vector& name) { return parsed(request_der({version_ok, name, request_list})); };
    EXPECT_FALSE(with_name(ocsp_tlv(0xA1, {})));
    EXPECT_FALSE(with_name(ocsp_tlv(0xA1, ocsp_concat({ocsp_tlv(0x81, {0x61}), ocsp_tlv(0x81, {0x62})}))));
    EXPECT_FALSE(with_name(ocsp_tlv(0x81, {0x61})));
    EXPECT_FALSE(parsed(request_der({ocsp_tlv(0xA1, ocsp_tlv(0x81, {0x61}))})));
    EXPECT_FALSE(parsed(request_der({ocsp_tlv(0x04, {})})));
    EXPECT_FALSE(parsed(request_der({ocsp_seq({ocsp_tlv(0x04, {})})})));
    EXPECT_FALSE(parsed(request_der({ocsp_seq({ocsp_seq({})})})));
    EXPECT_FALSE(parsed(request_der({ocsp_seq({ocsp_seq({ocsp_tlv(0x04, {})})})})));
    EXPECT_FALSE(parsed(request_der({ocsp_seq({})})));
    auto request_with_certid = [&](const byte_vector& id) { return parsed(request_der({ocsp_seq({ocsp_seq({id})})})); };
    EXPECT_FALSE(request_with_certid(ocsp_seq({})));
    EXPECT_FALSE(request_with_certid(ocsp_seq({alg, ocsp_digest(0xAA), ocsp_digest(0xBB)})));
    EXPECT_FALSE(request_with_certid(
            ocsp_seq({alg, ocsp_digest(0xAA), ocsp_octet(byte_vector(20, 0xBB)), ocsp_integer({0x01})})));
    EXPECT_FALSE(request_with_certid(ocsp_seq({alg, ocsp_digest(0xAA), ocsp_digest(0xBB), ocsp_integer({0x00})})));
    EXPECT_FALSE(request_with_certid(ocsp_seq({alg, ocsp_digest(0xAA), ocsp_digest(0xBB), ocsp_integer({0x80})})));
    EXPECT_FALSE(request_with_certid(
            ocsp_seq({alg, ocsp_digest(0xAA), ocsp_digest(0xBB), ocsp_integer({0x01}), ocsp_tlv(0x05, {})})));
    const optional<ocsp_request> parsed_ok = ocsp_request::parse(request_der({request_list}).view());
    ASSERT_TRUE(parsed_ok.has_value());
    const byte_vector ext = ocsp_extension_tlv(ocsp_oid("06032a0304"), ocsp_tlv(0x05, {}), false);
    const byte_vector single_ext = ocsp_tlv(0xA0, ocsp_seq({ext}));
    const optional<ocsp_request> with_single_ext =
            ocsp_request::parse(request_der({ocsp_seq({ocsp_seq({certid, single_ext})})}).view());
    ASSERT_TRUE(with_single_ext.has_value());
    auto with_entry = [&](const byte_vector& entry) { return parsed(request_der({ocsp_seq({entry})})); };
    EXPECT_FALSE(with_entry(ocsp_seq({certid, ocsp_tlv(0x81, {})})));
    EXPECT_FALSE(with_entry(ocsp_seq({certid, ocsp_tlv(0xA0, {})})));
    EXPECT_FALSE(with_entry(ocsp_seq({certid, ocsp_tlv(0xA0, ocsp_tlv(0x04, {}))})));
    EXPECT_FALSE(with_entry(ocsp_seq({certid, single_ext, ocsp_tlv(0x05, {})})));
    const byte_vector nonce_oid = ocsp_oid("06092b0601050507300102");
    const byte_vector nonce_ext = ocsp_extension_tlv(nonce_oid, ocsp_octet(ocsp_ascii("ab")), false);
    const byte_vector request_ext = ocsp_tlv(0xA2, ocsp_seq({nonce_ext}));
    const optional<ocsp_request> with_ext = ocsp_request::parse(request_der({request_list, request_ext}).view());
    ASSERT_TRUE(with_ext.has_value());
    EXPECT_TRUE(with_ext->has_nonce());
    EXPECT_EQ(with_ext->nonce().size(), 2u);
    EXPECT_FALSE(parsed(request_der({request_list, ocsp_tlv(0x82, ocsp_seq({nonce_ext}))})));
    EXPECT_FALSE(parsed(request_der({request_list, ocsp_tlv(0xA1, ocsp_seq({nonce_ext}))})));
    EXPECT_FALSE(parsed(request_der({request_list, ocsp_tlv(0xA2, {})})));
    EXPECT_FALSE(parsed(request_der({request_list, ocsp_tlv(0xA2, ocsp_tlv(0x04, {}))})));
    EXPECT_FALSE(parsed(
            request_der({request_list, ocsp_tlv(0xA2, ocsp_concat({ocsp_seq({nonce_ext}), ocsp_tlv(0x05, {})}))})));
    const byte_vector critical_ext = ocsp_extension_tlv(ocsp_oid("06032a0304"), ocsp_tlv(0x05, {}), true);
    EXPECT_FALSE(parsed(request_der({request_list, ocsp_tlv(0xA2, ocsp_seq({critical_ext}))})));
    EXPECT_FALSE(parsed(request_der({request_list, request_ext, ocsp_tlv(0x05, {})})));
    EXPECT_FALSE(parsed(request_der({request_list, request_ext, request_ext})));
    const byte_vector bad_nonce_ext = ocsp_extension_tlv(nonce_oid, ocsp_tlv(0x05, {}), false);
    EXPECT_FALSE(parsed(request_der({request_list, ocsp_tlv(0xA2, ocsp_seq({bad_nonce_ext}))})));

    const digest_algorithm algorithms[] = {digest_algorithm::sha1, digest_algorithm::sha256, digest_algorithm::sha384,
                                           digest_algorithm::sha512};
    for (const digest_algorithm algorithm: algorithms) {
        const optional<ocsp_request> request = ocsp_request::create(*leaf, *issuer, algorithm);
        ASSERT_TRUE(request.has_value());
        const byte_vector der = request->der();
        const optional<ocsp_request> reparsed = ocsp_request::parse(der.view());
        ASSERT_TRUE(reparsed.has_value());
        ASSERT_EQ(reparsed->cert_ids().size(), 1u);
        EXPECT_EQ(reparsed->cert_ids()[0].hash_algorithm, algorithm);
        EXPECT_EQ(reparsed->cert_ids()[0].serial_number, "3001");
    }
    const byte_vector high_bit_serial_cert =
            ocsp_synthetic_certificate(ocsp_directory_name("Issuer"), ocsp_directory_name("Leaf"), {}, {0x00, 0x80},
                                       "200101000000Z", "491231235959Z");
    const optional<x509_cert> high_bit_leaf = x509_cert::parse(high_bit_serial_cert.view());
    ASSERT_TRUE(high_bit_leaf.has_value());
    ASSERT_EQ(high_bit_leaf->serial_number(), "80");
    const optional<ocsp_request> high_bit_request = ocsp_request::create(*high_bit_leaf, *issuer);
    ASSERT_TRUE(high_bit_request.has_value());
    const optional<ocsp_request> high_bit_reparsed = ocsp_request::parse(high_bit_request->der().view());
    ASSERT_TRUE(high_bit_reparsed.has_value());
    EXPECT_EQ(high_bit_reparsed->cert_ids()[0].serial_number, "80");
    ASSERT_FALSE(high_bit_reparsed->cert_ids().empty());
    const ocsp_cert_id high_bit_id = high_bit_reparsed->cert_ids()[0];
    const byte_vector high_bit_single =
            ocsp_seq({ocsp_build_cert_id(ocsp_algorithm(), ocsp_octet(high_bit_id.issuer_name_hash),
                                         ocsp_octet(high_bit_id.issuer_key_hash), ocsp_integer({0x00, 0x80})),
                      ocsp_tlv(0x80, {}), ocsp_gen_time()});
    const byte_vector high_bit_tbs = ocsp_default_tbs(ocsp_responder_name(ocsp_seq({})), ocsp_seq({high_bit_single}));
    const optional<ocsp_response> high_bit_response = ocsp_response::parse(
            ocsp_envelope(ocsp_basic(high_bit_tbs, ocsp_algorithm(), ocsp_default_signature())).view());
    ASSERT_TRUE(high_bit_response.has_value());
    const optional<ocsp_single_response> high_bit_status = high_bit_response->find_status(*high_bit_leaf, *issuer);
    ASSERT_TRUE(high_bit_status.has_value());
    EXPECT_EQ(high_bit_status->status, ocsp_certificate_status::good);
    EXPECT_EQ(high_bit_status->cert_id.serial_number, "80");
}

TEST(OCSPTest, CoversOcspDelegatedResponderChecksWithValidSignatureAlgorithm) {
    const byte_vector issuer_name = ocsp_directory_name("Synthetic Issuer CA");
    const byte_vector responder_name = ocsp_directory_name("Synthetic Responder");
    const byte_vector spki = ocsp_dummy_spki();
    const byte_vector signature_algorithm = ocsp_signature_algorithm();
    const optional<x509_cert> issuer = x509_cert::parse(
            ocsp_synthetic_certificate(issuer_name, issuer_name, {}, {0x01}, "200101000000Z", "491231235959Z", spki)
                    .view());
    ASSERT_TRUE(issuer.has_value());
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    ASSERT_TRUE(leaf.has_value());
    auto make_responder = [&](const vector<byte_vector>& extensions, const char* not_before, const char* not_after) {
        return ocsp_synthetic_certificate(issuer_name, responder_name, extensions, {0x02}, not_before, not_after, spki);
    };
    auto make_response = [&](const byte_vector& responder_certificate) {
        const byte_vector tbs = ocsp_default_tbs(ocsp_responder_name(responder_name), ocsp_seq({ocsp_good_single()}));
        const byte_vector basic = ocsp_basic(tbs, signature_algorithm, ocsp_default_signature(),
                                             ocsp_tlv(0xA0, ocsp_seq({responder_certificate})));
        return ocsp_response::parse(ocsp_envelope(basic).view());
    };
    const vector<byte_vector> valid_extensions = ocsp_responder_extensions(true, true, false);
    const byte_vector valid_certificate = make_responder(valid_extensions, "200101000000Z", "491231235959Z");
    const optional<x509_cert> responder = x509_cert::parse(valid_certificate.view());
    ASSERT_TRUE(responder.has_value());
    const optional<ocsp_response> valid = make_response(valid_certificate);
    ASSERT_TRUE(valid.has_value());
    EXPECT_FALSE(valid->verify_signature(*issuer));
    EXPECT_FALSE(valid->verify_signature(*responder));
    EXPECT_FALSE(valid->verify_signature(x509_cert()));
    EXPECT_FALSE(valid->verify_signature(*issuer, vector<x509_cert>{}));
    EXPECT_FALSE(valid->verify_signature(x509_cert(), vector<x509_cert>{}));
    auto make_response_with_name = [&](const byte_vector& responder_id_name, const byte_vector& responder_certificate) {
        const byte_vector tbs =
                ocsp_default_tbs(ocsp_responder_name(responder_id_name), ocsp_seq({ocsp_good_single()}));
        const byte_vector basic = ocsp_basic(tbs, signature_algorithm, ocsp_default_signature(),
                                             ocsp_tlv(0xA0, ocsp_seq({responder_certificate})));
        return ocsp_response::parse(ocsp_envelope(basic).view());
    };
    const optional<ocsp_response> mismatched_responder =
            make_response_with_name(ocsp_directory_name("Other OCSP Name"), valid_certificate);
    ASSERT_TRUE(mismatched_responder.has_value());
    EXPECT_FALSE(mismatched_responder->verify_signature(*issuer));
    EXPECT_FALSE(mismatched_responder->verify_signature(*issuer, vector<x509_cert>{}));
    const byte_vector malformed_spki_algorithm = ocsp_seq({ocsp_oid("06032a0304"), ocsp_tlv(0x05, {})});
    const vector<byte_vector> malformed_spkis{
            ocsp_seq({ocsp_tlv(0x04, {})}),
            ocsp_seq({malformed_spki_algorithm}),
            ocsp_seq({malformed_spki_algorithm, ocsp_tlv(0x04, {0x00, 0x01})}),
            ocsp_seq({malformed_spki_algorithm, ocsp_tlv(0x03, {})}),
            ocsp_seq({malformed_spki_algorithm, ocsp_tlv(0x03, {0x01, 0x01})}),
            ocsp_seq({malformed_spki_algorithm, ocsp_tlv(0x03, {0x00, 0x01}), ocsp_tlv(0x05, {})}),
    };
    for (const byte_vector& malformed_spki: malformed_spkis) {
        const optional<x509_cert> malformed_issuer =
                x509_cert::parse(ocsp_synthetic_certificate(issuer_name, issuer_name, {}, {0x04}, "200101000000Z",
                                                            "491231235959Z", malformed_spki)
                                         .view());
        ASSERT_TRUE(malformed_issuer.has_value());
        EXPECT_FALSE(valid->verify_signature(*malformed_issuer));
    }

    const byte_vector digest_tbs =
            ocsp_default_tbs(ocsp_responder_name(responder_name), ocsp_seq({ocsp_good_single()}));
    const optional<ocsp_response> invalid_algorithm =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(digest_tbs, ocsp_algorithm(), ocsp_default_signature(),
                                                          ocsp_tlv(0xA0, ocsp_seq({valid_certificate}))))
                                         .view());
    ASSERT_TRUE(invalid_algorithm.has_value());
    EXPECT_FALSE(invalid_algorithm->verify_signature(*issuer));
    EXPECT_FALSE(invalid_algorithm->verify_signature(*issuer, vector<x509_cert>{}));
    const optional<ocsp_request> leaf_request = ocsp_request::create(*leaf, *issuer);
    ASSERT_TRUE(leaf_request.has_value());
    EXPECT_EQ(invalid_algorithm->verify_response(*leaf_request, *issuer).error, ocsp_verify_error::bad_signature);

    const optional<ocsp_response> unknown_critical = make_response(
            make_responder(ocsp_responder_extensions(true, true, true), "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(unknown_critical.has_value());
    EXPECT_FALSE(unknown_critical->verify_signature(*issuer));
    EXPECT_FALSE(unknown_critical->verify_signature(*issuer, vector<x509_cert>{}));
    const optional<ocsp_response> expired =
            make_response(make_responder(valid_extensions, "200101000000Z", "210101000000Z"));
    ASSERT_TRUE(expired.has_value());
    EXPECT_FALSE(expired->verify_signature(*issuer));
    EXPECT_FALSE(expired->verify_signature(*issuer, vector<x509_cert>{}));
    const optional<ocsp_response> not_yet_valid =
            make_response(make_responder(valid_extensions, "490101000000Z", "491231235959Z"));
    ASSERT_TRUE(not_yet_valid.has_value());
    EXPECT_FALSE(not_yet_valid->verify_signature(*issuer));
    EXPECT_FALSE(not_yet_valid->verify_signature(*issuer, vector<x509_cert>{}));
    const optional<ocsp_response> no_ku = make_response(
            make_responder(ocsp_responder_extensions(true, false, false), "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(no_ku.has_value());
    EXPECT_FALSE(no_ku->verify_signature(*issuer));
    const optional<ocsp_response> no_eku = make_response(
            make_responder(ocsp_responder_extensions(false, true, false), "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(no_eku.has_value());
    EXPECT_FALSE(no_eku->verify_signature(*issuer));
    const optional<ocsp_response> no_extensions = make_response(make_responder({}, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(no_extensions.has_value());
    EXPECT_FALSE(no_extensions->verify_signature(*issuer));
    EXPECT_FALSE(no_extensions->verify_signature(*issuer, vector<x509_cert>{}));

    const vector<byte_vector> bad_ku_extensions{
            ocsp_extension_tlv(ocsp_oid("0603551d25"), ocsp_seq({ocsp_oid("06082b06010505070309")}), false),
            ocsp_extension_tlv(ocsp_oid("0603551d0f"), ocsp_tlv(0x03, {0x08, 0x80}), true)};
    const optional<ocsp_response> bad_ku =
            make_response(make_responder(bad_ku_extensions, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(bad_ku.has_value());
    EXPECT_FALSE(bad_ku->verify_signature(*issuer));
    const vector<byte_vector> server_auth_extensions{
            ocsp_extension_tlv(ocsp_oid("0603551d25"), ocsp_seq({ocsp_oid("06082b06010505070301")}), false),
            ocsp_extension_tlv(ocsp_oid("0603551d0f"), ocsp_tlv(0x03, {0x07, 0x80}), true)};
    const optional<ocsp_response> server_auth =
            make_response(make_responder(server_auth_extensions, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(server_auth.has_value());
    EXPECT_FALSE(server_auth->verify_signature(*issuer));
    const vector<byte_vector> mixed_extensions{
            ocsp_extension_tlv(ocsp_oid("06032a0304"), ocsp_tlv(0x05, {}), false),
            ocsp_extension_tlv(ocsp_oid("0603551d25"),
                               ocsp_seq({ocsp_oid("06082b06010505070301"), ocsp_oid("06082b06010505070309")}), false),
            ocsp_extension_tlv(ocsp_oid("0603551d0f"), ocsp_tlv(0x03, {0x07, 0x80}), true)};
    const optional<ocsp_response> mixed =
            make_response(make_responder(mixed_extensions, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(mixed.has_value());
    EXPECT_FALSE(mixed->verify_signature(*issuer));
    EXPECT_FALSE(mixed->verify_signature(*issuer, vector<x509_cert>{}));

    const optional<x509_cert> empty_spki_issuer = x509_cert::parse(
            ocsp_synthetic_certificate(issuer_name, issuer_name, {}, {0x03}, "200101000000Z", "491231235959Z").view());
    ASSERT_TRUE(empty_spki_issuer.has_value());
    EXPECT_FALSE(valid->verify_signature(*empty_spki_issuer));
    EXPECT_FALSE(valid->find_status(*leaf, *empty_spki_issuer).has_value());

    const ocsp_response empty;
    EXPECT_EQ(empty.produced_at(), system_clock::time_point());
    EXPECT_EQ(empty.responder_id_type(), ocsp_responder_id_type::by_name);
    EXPECT_TRUE(empty.responder_name().empty());
    EXPECT_TRUE(empty.responder_key_hash().empty());
    EXPECT_FALSE(empty.verify_signature(x509_cert(), vector<x509_cert>{}));

    const string wrong_label = pem_encode("OCSP REQUEST", valid->raw());
    EXPECT_FALSE(ocsp_response::parse_pem(wrong_label.view()).has_value());
    EXPECT_FALSE(ocsp_response::parse_pem(string_view("not pem")).has_value());
}

TEST(OCSPTest, CoversOcspChainTrustFailureBranches) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> responder = fixture_cert("ocsp_thirdparty_responder.crt");
    const optional<x509_cert> responder_ca = fixture_cert("ocsp_thirdparty_ca.crt");
    const optional<x509_cert> root = fixture_cert("revocation_root.crt");
    ASSERT_TRUE(issuer.has_value());
    ASSERT_TRUE(responder.has_value());
    ASSERT_TRUE(responder_ca.has_value());
    ASSERT_TRUE(root.has_value());
    const byte_vector ca_subject = ocsp_certificate_subject_name(*responder_ca);
    const byte_vector ca_spki = responder_ca->subject_public_key_info();
    ASSERT_FALSE(ca_subject.empty());
    ASSERT_FALSE(ca_spki.empty());
    const optional<byte_vector> responder_only_der = ocsp_with_certificates("ocsp_thirdparty.der", {responder->der()});
    ASSERT_TRUE(responder_only_der.has_value());
    const optional<ocsp_response> responder_only = ocsp_response::parse(responder_only_der->view());
    ASSERT_TRUE(responder_only.has_value());

    const byte_vector basic_constraints_oid = ocsp_oid("0603551d13");
    const byte_vector key_usage_oid = ocsp_oid("0603551d0f");
    const byte_vector basic_constraints =
            ocsp_extension_tlv(basic_constraints_oid, ocsp_seq({ocsp_tlv(0x01, {0xFF})}), true);
    const byte_vector key_usage_key_cert_sign = ocsp_extension_tlv(key_usage_oid, ocsp_tlv(0x03, {0x06, 0x04}), true);
    auto parse_certificate = [&](const byte_vector& der) { return x509_cert::parse(der.view()); };
    auto make_fake_ca = [&](const byte_vector& spki, const vector<byte_vector>& extensions, const char* not_before,
                            const char* not_after) {
        return ocsp_synthetic_certificate(ca_subject, ca_subject, extensions, {0x33}, not_before, not_after, spki);
    };
    auto verify_with = [&](const x509_cert& ca) {
        return responder_only->verify_signature(*issuer, vector<x509_cert>{ca});
    };

    const optional<x509_cert> bad_key = parse_certificate(make_fake_ca(
            ocsp_dummy_spki(), {basic_constraints, key_usage_key_cert_sign}, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(bad_key.has_value());
    EXPECT_FALSE(verify_with(*bad_key));

    const optional<x509_cert> not_ca = parse_certificate(make_fake_ca(ca_spki, {}, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(not_ca.has_value());
    EXPECT_FALSE(verify_with(*not_ca));

    const byte_vector ku_digital_signature_only = ocsp_extension_tlv(key_usage_oid, ocsp_tlv(0x03, {0x07, 0x80}), true);
    const optional<x509_cert> no_key_cert_sign = parse_certificate(
            make_fake_ca(ca_spki, {basic_constraints, ku_digital_signature_only}, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(no_key_cert_sign.has_value());
    EXPECT_FALSE(verify_with(*no_key_cert_sign));

    const optional<x509_cert> unknown_critical =
            parse_certificate(make_fake_ca(ca_spki,
                                           {basic_constraints, key_usage_key_cert_sign,
                                            ocsp_extension_tlv(ocsp_oid("06032a0304"), ocsp_tlv(0x05, {}), true)},
                                           "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(unknown_critical.has_value());
    EXPECT_FALSE(verify_with(*unknown_critical));

    const optional<x509_cert> expired_ca = parse_certificate(
            make_fake_ca(ca_spki, {basic_constraints, key_usage_key_cert_sign}, "200101000000Z", "210101000000Z"));
    ASSERT_TRUE(expired_ca.has_value());
    EXPECT_FALSE(verify_with(*expired_ca));

    const optional<x509_cert> future_ca = parse_certificate(
            make_fake_ca(ca_spki, {basic_constraints, key_usage_key_cert_sign}, "490101000000Z", "491231235959Z"));
    ASSERT_TRUE(future_ca.has_value());
    EXPECT_FALSE(verify_with(*future_ca));

    const optional<x509_cert> ca_without_key_usage =
            parse_certificate(make_fake_ca(ca_spki, {basic_constraints}, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(ca_without_key_usage.has_value());
    EXPECT_TRUE(verify_with(*ca_without_key_usage));
    EXPECT_TRUE(responder_only->verify_signature(*issuer, vector<x509_cert>{*root, *ca_without_key_usage}));

    const optional<x509_cert> complete_ca = parse_certificate(
            make_fake_ca(ca_spki, {basic_constraints, key_usage_key_cert_sign}, "200101000000Z", "491231235959Z"));
    ASSERT_TRUE(complete_ca.has_value());
    EXPECT_TRUE(verify_with(*complete_ca));

    const optional<byte_vector> embedded_der =
            ocsp_with_certificates("ocsp_thirdparty.der", {responder->der(), root->der(), responder_ca->der()});
    ASSERT_TRUE(embedded_der.has_value());
    const optional<ocsp_response> embedded_chain = ocsp_response::parse(embedded_der->view());
    ASSERT_TRUE(embedded_chain.has_value());
    EXPECT_FALSE(embedded_chain->verify_signature(*issuer));
    EXPECT_FALSE(embedded_chain->verify_signature(*issuer, vector<x509_cert>{}));
    EXPECT_TRUE(embedded_chain->verify_signature(*issuer, vector<x509_cert>{*responder_ca}));
}

TEST(OCSPTest, CoversOcspRequestEncodingLengthsAndFailureGuards) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    ASSERT_TRUE(issuer.has_value());
    ASSERT_TRUE(leaf.has_value());
    auto serial_certificate = [&](const size_t length) {
        byte_vector serial(length, 0x00);
        serial[0] = 0x01;
        return ocsp_synthetic_certificate(ocsp_directory_name("Encoding Issuer"), ocsp_directory_name("Encoding Leaf"),
                                          {}, serial, "200101000000Z", "491231235959Z");
    };
    const optional<x509_cert> medium = x509_cert::parse(serial_certificate(180).view());
    ASSERT_TRUE(medium.has_value());
    const optional<ocsp_request> medium_request = ocsp_request::create(*medium, *issuer);
    ASSERT_TRUE(medium_request.has_value());
    const byte_vector medium_der = medium_request->der();
    EXPECT_FALSE(medium_der.empty());
    const optional<ocsp_request> medium_reparsed = ocsp_request::parse(medium_der.view());
    ASSERT_TRUE(medium_reparsed.has_value());
    EXPECT_EQ(medium_reparsed->cert_ids()[0].serial_number.size(), 360u);
    const optional<x509_cert> huge = x509_cert::parse(serial_certificate(70000).view());
    ASSERT_TRUE(huge.has_value());
    const optional<ocsp_request> huge_request = ocsp_request::create(*huge, *issuer);
    ASSERT_TRUE(huge_request.has_value());
    EXPECT_FALSE(huge_request->der().empty());

    EXPECT_FALSE(ocsp_request::create(x509_cert(), *issuer).has_value());
    EXPECT_FALSE(ocsp_request::create(*leaf, x509_cert()).has_value());
    EXPECT_FALSE(ocsp_request::create(*leaf, *issuer, static_cast<digest_algorithm>(99)).has_value());
    const optional<x509_cert> empty_spki_issuer = x509_cert::parse(
            ocsp_synthetic_certificate(ocsp_directory_name("Encoding Issuer"), ocsp_directory_name("Encoding Issuer"),
                                       {}, {0x01}, "200101000000Z", "491231235959Z")
                    .view());
    ASSERT_TRUE(empty_spki_issuer.has_value());
    EXPECT_FALSE(ocsp_request::create(*leaf, *empty_spki_issuer).has_value());

    const optional<ocsp_request> built = ocsp_request::create(*leaf, *issuer);
    ASSERT_TRUE(built.has_value());
    const byte_vector built_der = built->der();
    const optional<ocsp_request> reparsed = ocsp_request::parse(built_der.view());
    ASSERT_TRUE(reparsed.has_value());
    EXPECT_TRUE(reparsed->der() == built_der);
    optional<ocsp_request> dirty_reparsed = ocsp_request::parse(built_der.view());
    ASSERT_TRUE(dirty_reparsed.has_value());
    const byte_vector nonce_bytes = ocsp_ascii("xy");
    EXPECT_TRUE(dirty_reparsed->set_nonce(nonce_bytes.view()));
    const byte_vector nonce_der = dirty_reparsed->der();
    EXPECT_FALSE(nonce_der == built_der);
    const optional<ocsp_request> nonce_request = ocsp_request::parse(nonce_der.view());
    ASSERT_TRUE(nonce_request.has_value());
    EXPECT_TRUE(nonce_request->has_nonce());
    EXPECT_FALSE(ocsp_request::parse(const_byte_view()).has_value());
    EXPECT_FALSE(ocsp_request::parse(ocsp_concat({built_der, ocsp_tlv(0x05, {})}).view()).has_value());

    auto request_der = [&](const vector<byte_vector>& tbs_parts) { return ocsp_seq({ocsp_seq(tbs_parts)}); };
    const byte_vector certid = ocsp_valid_cert_id();
    const byte_vector valid_list = ocsp_seq({ocsp_seq({certid})});
    EXPECT_FALSE(ocsp_request::parse(request_der({ocsp_tlv(0xA2, ocsp_seq({}))}).view()).has_value());
    EXPECT_FALSE(
            ocsp_request::parse(request_der({ocsp_seq({ocsp_seq({certid, ocsp_tlv(0x05, {})})})}).view()).has_value());
    EXPECT_FALSE(
            ocsp_request::parse(request_der({ocsp_seq({ocsp_seq({certid, ocsp_tlv(0x80, {})})})}).view()).has_value());
    EXPECT_FALSE(ocsp_request::parse(request_der({valid_list, ocsp_tlv(0x04, {})}).view()).has_value());
}

TEST(OCSPTest, CoversOcspFindStatusHashMismatchAndExtensionEdges) {
    const optional<x509_cert> leaf = fixture_cert("revocation_leaf_good.crt");
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    const optional<ocsp_response> good = fixture_ocsp("ocsp_good_sha256.der");
    ASSERT_TRUE(leaf.has_value());
    ASSERT_TRUE(issuer.has_value());
    ASSERT_TRUE(good.has_value());
    ASSERT_FALSE(good->responses().empty());
    const ocsp_cert_id base_id = good->responses()[0].cert_id;
    auto make_certid = [&](const byte_vector& name_hash, const byte_vector& key_hash, const byte_vector& serial) {
        return ocsp_build_cert_id(ocsp_algorithm(), ocsp_octet(name_hash), ocsp_octet(key_hash), ocsp_integer(serial));
    };
    const byte_vector serial_3001 = from_hex("3001").value();
    const byte_vector serial_3002 = from_hex("3002").value();
    auto response_with_certids = [&](const vector<byte_vector>& certids) {
        vector<byte_vector> singles;
        for (const byte_vector& certid: certids) {
            singles.push_back(ocsp_seq({certid, ocsp_tlv(0x80, {}), ocsp_gen_time()}));
        }
        const byte_vector tbs = ocsp_default_tbs(ocsp_responder_name(ocsp_seq({})), ocsp_seq(singles));
        return ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs, ocsp_algorithm(), ocsp_default_signature())).view());
    };
    const byte_vector base_id_der = make_certid(base_id.issuer_name_hash, base_id.issuer_key_hash, serial_3001);
    const optional<ocsp_response> matching = response_with_certids({base_id_der});
    ASSERT_TRUE(matching.has_value());
    EXPECT_TRUE(matching->find_status(*leaf, *issuer).has_value());
    byte_vector bad_name = base_id.issuer_name_hash;
    bad_name[0] ^= 0x01;
    const byte_vector bad_key = [&]() {
        byte_vector key = base_id.issuer_key_hash;
        key[0] ^= 0x01;
        return key;
    }();
    const optional<ocsp_response> wrong_name =
            response_with_certids({make_certid(bad_name, base_id.issuer_key_hash, serial_3001)});
    ASSERT_TRUE(wrong_name.has_value());
    EXPECT_FALSE(wrong_name->find_status(*leaf, *issuer).has_value());
    const optional<ocsp_response> wrong_key =
            response_with_certids({make_certid(base_id.issuer_name_hash, bad_key, serial_3001)});
    ASSERT_TRUE(wrong_key.has_value());
    EXPECT_FALSE(wrong_key->find_status(*leaf, *issuer).has_value());
    const optional<ocsp_response> wrong_serial =
            response_with_certids({make_certid(base_id.issuer_name_hash, base_id.issuer_key_hash, serial_3002)});
    ASSERT_TRUE(wrong_serial.has_value());
    EXPECT_FALSE(wrong_serial->find_status(*leaf, *issuer).has_value());
    const byte_vector other_id_der = make_certid(base_id.issuer_name_hash, base_id.issuer_key_hash, serial_3002);
    const optional<ocsp_response> two_responses = response_with_certids({other_id_der, base_id_der});
    ASSERT_TRUE(two_responses.has_value());
    EXPECT_TRUE(two_responses->find_status(*leaf, *issuer).has_value());
    const byte_vector serial_3003 = from_hex("3003").value();
    const byte_vector miss_first = make_certid(base_id.issuer_name_hash, base_id.issuer_key_hash, serial_3002);
    const byte_vector miss_second = make_certid(base_id.issuer_name_hash, base_id.issuer_key_hash, serial_3003);
    const optional<ocsp_response> no_matches = response_with_certids({miss_first, miss_second});
    ASSERT_TRUE(no_matches.has_value());
    EXPECT_FALSE(no_matches->find_status(*leaf, *issuer).has_value());

    const byte_vector signature_algorithm = ocsp_signature_algorithm();
    const byte_vector responder = ocsp_responder_name(ocsp_seq({}));
    auto parsed_with_extensions = [&](const vector<byte_vector>& extensions) {
        const byte_vector tbs = ocsp_seq(
                {responder, ocsp_gen_time(), ocsp_seq({ocsp_good_single()}), ocsp_tlv(0xA1, ocsp_seq(extensions))});
        return ocsp_response::parse(
                ocsp_envelope(ocsp_basic(tbs, signature_algorithm, ocsp_default_signature())).view());
    };
    EXPECT_FALSE(parsed_with_extensions({ocsp_seq({})}).has_value());
    const byte_vector ext1 = ocsp_extension_tlv(ocsp_oid("06032a0304"), ocsp_tlv(0x05, {}), false);
    const byte_vector ext2 = ocsp_extension_tlv(ocsp_oid("06032a0305"), ocsp_tlv(0x05, {}), false);
    const optional<ocsp_response> distinct = parsed_with_extensions({ext1, ext2});
    ASSERT_TRUE(distinct.has_value());
    EXPECT_FALSE(distinct->has_unknown_critical_extension());
    const byte_vector nonce_oid = ocsp_oid("06092b0601050507300102");
    EXPECT_FALSE(parsed_with_extensions({ocsp_extension_tlv(nonce_oid, byte_vector(), false)}).has_value());
    const byte_vector good_nonce = ocsp_extension_tlv(nonce_oid, ocsp_octet(ocsp_ascii("xy")), false);
    const optional<ocsp_response> with_nonce = parsed_with_extensions({good_nonce, ext1});
    ASSERT_TRUE(with_nonce.has_value());
    EXPECT_TRUE(with_nonce->has_nonce());
    EXPECT_EQ(with_nonce->nonce().size(), 2u);

    const byte_vector tbs_standard =
            ocsp_default_tbs(ocsp_responder_name(ocsp_seq({})), ocsp_seq({ocsp_good_single()}));
    const byte_vector bad_certs = ocsp_tlv(0xA0, ocsp_concat({ocsp_seq({}), ocsp_tlv(0x05, {})}));
    EXPECT_FALSE(ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs_standard, signature_algorithm,
                                                               ocsp_default_signature(), bad_certs))
                                              .view())
                         .has_value());
    const optional<ocsp_response> wrong_certs_tag = ocsp_response::parse(
            ocsp_envelope(ocsp_basic(tbs_standard, signature_algorithm, ocsp_default_signature(), ocsp_tlv(0xA1, {})))
                    .view());
    EXPECT_FALSE(wrong_certs_tag.has_value());
    const byte_vector certid = ocsp_valid_cert_id();
    const byte_vector single_with_context_extra =
            ocsp_seq({certid, ocsp_tlv(0x80, {}), ocsp_gen_time(), ocsp_tlv(0xA2, {})});
    const byte_vector tbs_extra =
            ocsp_default_tbs(ocsp_responder_name(ocsp_seq({})), ocsp_seq({single_with_context_extra}));
    EXPECT_FALSE(ocsp_response::parse(
                         ocsp_envelope(ocsp_basic(tbs_extra, signature_algorithm, ocsp_default_signature())).view())
                         .has_value());
}

TEST(OCSPTest, CoversPrimitiveKeyResponderAndInvalidIssuerKey) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    ASSERT_TRUE(issuer.has_value());

    const byte_vector key_hash(20, 0x11);
    const byte_vector responses = ocsp_seq({ocsp_good_single()});
    const byte_vector tbs = ocsp_seq({ocsp_tlv(0xA2, ocsp_octet(key_hash)), ocsp_gen_time(), responses});
    const optional<ocsp_response> parsed =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs, ocsp_algorithm(), ocsp_default_signature())).view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->responder_id_type(), ocsp_responder_id_type::by_key);
    EXPECT_EQ(parsed->responder_key_hash().size(), key_hash.size());
    EXPECT_FALSE(parsed->verify_signature(*issuer));

    const byte_vector issuer_name = ocsp_directory_name("Issuer Without Key");
    const byte_vector synthetic_der =
            ocsp_synthetic_certificate(issuer_name, issuer_name, {}, {0x01}, "200101000000Z", "491231235959Z");
    const optional<x509_cert> no_key_issuer = x509_cert::parse(synthetic_der.view());
    ASSERT_TRUE(no_key_issuer.has_value());
    const optional<ocsp_response> response = fixture_ocsp("ocsp_good_sha256.der");
    ASSERT_TRUE(response.has_value());
    EXPECT_FALSE(response->verify_signature(*no_key_issuer));
    EXPECT_FALSE(response->verify_signature(*no_key_issuer, vector<x509_cert>{}));
}

TEST(OCSPTest, CoversOcspRequestEncodingExactLengthBoundaries) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    ASSERT_TRUE(issuer.has_value());
    auto roundtrip = [&](const size_t serial_length) {
        byte_vector serial(serial_length, 0x00);
        serial[0] = 0x01;
        const byte_vector certificate_der =
                ocsp_synthetic_certificate(ocsp_directory_name("Encoding Issuer"), ocsp_directory_name("Encoding Leaf"),
                                           {}, serial, "200101000000Z", "491231235959Z");
        const optional<x509_cert> certificate = x509_cert::parse(certificate_der.view());
        if (!certificate) {
            return false;
        }
        const optional<ocsp_request> request = ocsp_request::create(*certificate, *issuer);
        if (!request) {
            return false;
        }
        const optional<ocsp_request> reparsed = ocsp_request::parse(request->der().view());
        if (!reparsed || reparsed->cert_ids().empty()) {
            return false;
        }
        return reparsed->cert_ids()[0].serial_number.size() == serial_length * 2;
    };
    EXPECT_TRUE(roundtrip(0x80));
    EXPECT_TRUE(roundtrip(0x100));
    EXPECT_TRUE(roundtrip(0x10000));
}

TEST(OCSPTest, AcceptsUnknownStatusSixAndRejectsStatusSeven) {
    const byte_t status_six[] = {0x30, 0x03, 0x0A, 0x01, 0x06};
    const optional<ocsp_response> response = ocsp_response::parse(const_byte_view(status_six, sizeof(status_six)));
    ASSERT_TRUE(response.has_value());
    EXPECT_TRUE(response->is_valid());
    EXPECT_FALSE(response->is_successful());
    EXPECT_EQ(response->status(), ocsp_response_status::unknown);
    const byte_t status_seven[] = {0x30, 0x03, 0x0A, 0x01, 0x07};
    EXPECT_FALSE(ocsp_response::parse(const_byte_view(status_seven, sizeof(status_seven))).has_value());
}

TEST(OCSPTest, AcceptsRevocationReasonTenBoundary) {
    const byte_vector alg = ocsp_algorithm();
    const byte_vector responder = ocsp_responder_name(ocsp_seq({}));
    const byte_vector certid = ocsp_valid_cert_id();
    const byte_vector revoked_entry =
            ocsp_tlv(0xA1, ocsp_concat({ocsp_gen_time(), ocsp_tlv(0xA0, ocsp_tlv(0x0A, {0x0A}))}));
    const byte_vector tbs = ocsp_default_tbs(responder, ocsp_seq({ocsp_seq({certid, revoked_entry, ocsp_gen_time()})}));
    const optional<ocsp_response> response =
            ocsp_response::parse(ocsp_envelope(ocsp_basic(tbs, alg, ocsp_default_signature())).view());
    ASSERT_TRUE(response.has_value());
    ASSERT_EQ(response->responses().size(), 1u);
    EXPECT_EQ(response->responses()[0].status, ocsp_certificate_status::revoked);
    EXPECT_TRUE(response->responses()[0].has_revocation_reason);
    EXPECT_EQ(response->responses()[0].revocation_reason, 10u);
}

TEST(OCSPTest, CoversOcspChainTrustDepthBoundary) {
    const optional<x509_cert> issuer = fixture_cert("revocation_intermediate.crt");
    ASSERT_TRUE(issuer.has_value());
    const string chain_pem = R"PEM(
-----BEGIN CERTIFICATE-----
MIICQjCCAeegAwIBAgICArwwCgYIKoZIzj0EAwIwIjEgMB4GA1UEAwwXTmVGb3Jj
ZSBPQ1NQIENoYWluIENBIDEwIBcNMjAwMTAxMDAwMDAwWhgPMjA1MDAxMDEwMDAw
MDBaMC0xKzApBgNVBAMMIk5lRm9yY2UgVGhpcmQgUGFydHkgT0NTUCBSZXNwb25k
ZXIwggEiMA0GCSqGSIb3DQEBAQUAA4IBDwAwggEKAoIBAQCu4KkLaePnCdgslCPh
yVKrw0Ut5ZBqmQE+pyg8zhJZ07QnLqsgT48XfgUjH4SOgQsG05PEnJ2H1/PhM278
m5voPuQqIYA+Px1zFZx/EO8yJHRdpftZcFm/xUMH3HyNI83zw7qsDh7DwP3AQMw7
KSjiM53JK0K0M1kLiihAGwSilvPeCmAdK5jeGy/l0CWdR1hg4VyePvXEO79k4piE
YJkSVi7Syq0rou3O7kMub2qp3yL8WqgCfz5re1wrvKcbHV/SRPiMulgK5bx9zqRY
eE1RiAZ8GF++Ojt1HtF4f9CPfUKECZxaFrdaa0vOJ3E7GJswqxIfU51vO2paLNC6
LfXNAgMBAAGjNTAzMAwGA1UdEwEB/wQCMAAwDgYDVR0PAQH/BAQDAgeAMBMGA1Ud
JQQMMAoGCCsGAQUFBwMJMAoGCCqGSM49BAMCA0kAMEYCIQDAIBCvDeB++xU5QGS2
3+wWUPbJtKF060u6D3qpd8zeFwIhAP8VqXA2gcZNX97iVO6vwJfSHuZdp8aRwgoC
9xc5hKsm
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIBVzCB/6ADAgECAgIDITAKBggqhkjOPQQDAjAiMSAwHgYDVQQDDBdOZUZvcmNl
IE9DU1AgQ2hhaW4gQ0EgMjAgFw0yMDAxMDEwMDAwMDBaGA8yMDUwMDEwMTAwMDAw
MFowIjEgMB4GA1UEAwwXTmVGb3JjZSBPQ1NQIENoYWluIENBIDEwWTATBgcqhkjO
PQIBBggqhkjOPQMBBwNCAARWC4pR1cvIA0C4E50MaJgpsR3coDYl5VQ7cV3wgXo6
+rS3h/hVDgqQxg46Ld92WRcvfxm/BIReicZOHEdW9TbGoyMwITAPBgNVHRMBAf8E
BTADAQH/MA4GA1UdDwEB/wQEAwIBBjAKBggqhkjOPQQDAgNHADBEAiAJKaNEDPU5
m29+/2IkWVWTNoAmPksLMwXkjky6C0qlpAIgcPrTE/02HI13SELWVDYHpdE5C7g+
qberOnwK3kGfo6U=
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIBWDCB/6ADAgECAgIDIjAKBggqhkjOPQQDAjAiMSAwHgYDVQQDDBdOZUZvcmNl
IE9DU1AgQ2hhaW4gQ0EgMzAgFw0yMDAxMDEwMDAwMDBaGA8yMDUwMDEwMTAwMDAw
MFowIjEgMB4GA1UEAwwXTmVGb3JjZSBPQ1NQIENoYWluIENBIDIwWTATBgcqhkjO
PQIBBggqhkjOPQMBBwNCAARWC4pR1cvIA0C4E50MaJgpsR3coDYl5VQ7cV3wgXo6
+rS3h/hVDgqQxg46Ld92WRcvfxm/BIReicZOHEdW9TbGoyMwITAPBgNVHRMBAf8E
BTADAQH/MA4GA1UdDwEB/wQEAwIBBjAKBggqhkjOPQQDAgNIADBFAiBKDUZ2KRIC
PuuhdkopqGGxE7TXnhJPNpzGq4krh9ePMgIhAK0t69xqGWHqzFHXq3GtuCUss17W
op5p+5zJniSeVoID
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIBWDCB/6ADAgECAgIDIzAKBggqhkjOPQQDAjAiMSAwHgYDVQQDDBdOZUZvcmNl
IE9DU1AgQ2hhaW4gQ0EgNDAgFw0yMDAxMDEwMDAwMDBaGA8yMDUwMDEwMTAwMDAw
MFowIjEgMB4GA1UEAwwXTmVGb3JjZSBPQ1NQIENoYWluIENBIDMwWTATBgcqhkjO
PQIBBggqhkjOPQMBBwNCAARWC4pR1cvIA0C4E50MaJgpsR3coDYl5VQ7cV3wgXo6
+rS3h/hVDgqQxg46Ld92WRcvfxm/BIReicZOHEdW9TbGoyMwITAPBgNVHRMBAf8E
BTADAQH/MA4GA1UdDwEB/wQEAwIBBjAKBggqhkjOPQQDAgNIADBFAiB9IYcl0H8G
ifdefSk+YZcSyQftT8MosEZ7+32aBvQVbAIhAIlACZzajiZVkhV8+viGuZ1elDp7
7NYGE+MM58om/WkM
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIBWTCB/6ADAgECAgIDJDAKBggqhkjOPQQDAjAiMSAwHgYDVQQDDBdOZUZvcmNl
IE9DU1AgQ2hhaW4gQ0EgNTAgFw0yMDAxMDEwMDAwMDBaGA8yMDUwMDEwMTAwMDAw
MFowIjEgMB4GA1UEAwwXTmVGb3JjZSBPQ1NQIENoYWluIENBIDQwWTATBgcqhkjO
PQIBBggqhkjOPQMBBwNCAARWC4pR1cvIA0C4E50MaJgpsR3coDYl5VQ7cV3wgXo6
+rS3h/hVDgqQxg46Ld92WRcvfxm/BIReicZOHEdW9TbGoyMwITAPBgNVHRMBAf8E
BTADAQH/MA4GA1UdDwEB/wQEAwIBBjAKBggqhkjOPQQDAgNJADBGAiEA8w5UnMSq
WdrOYXvy6vODASjfK9pwFD/DO12IuACJ4AsCIQDyh7nIq/2nwH2zCYUjrbRLj4+N
saVcXWJmuJReU0W5zg==
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIBWDCB/6ADAgECAgIDJTAKBggqhkjOPQQDAjAiMSAwHgYDVQQDDBdOZUZvcmNl
IE9DU1AgQ2hhaW4gQ0EgNjAgFw0yMDAxMDEwMDAwMDBaGA8yMDUwMDEwMTAwMDAw
MFowIjEgMB4GA1UEAwwXTmVGb3JjZSBPQ1NQIENoYWluIENBIDUwWTATBgcqhkjO
PQIBBggqhkjOPQMBBwNCAARWC4pR1cvIA0C4E50MaJgpsR3coDYl5VQ7cV3wgXo6
+rS3h/hVDgqQxg46Ld92WRcvfxm/BIReicZOHEdW9TbGoyMwITAPBgNVHRMBAf8E
BTADAQH/MA4GA1UdDwEB/wQEAwIBBjAKBggqhkjOPQQDAgNIADBFAiEAgNPJCxor
gkgtSm428vTHrla6KoUnQ/v9QDN2EKsnlhQCIAOD6hgpY3lI5K0vhNw/1dOYYTa3
VeSsZp4UI9Fehb9A
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIBWDCB/6ADAgECAgIDJjAKBggqhkjOPQQDAjAiMSAwHgYDVQQDDBdOZUZvcmNl
IE9DU1AgQ2hhaW4gQ0EgNzAgFw0yMDAxMDEwMDAwMDBaGA8yMDUwMDEwMTAwMDAw
MFowIjEgMB4GA1UEAwwXTmVGb3JjZSBPQ1NQIENoYWluIENBIDYwWTATBgcqhkjO
PQIBBggqhkjOPQMBBwNCAARWC4pR1cvIA0C4E50MaJgpsR3coDYl5VQ7cV3wgXo6
+rS3h/hVDgqQxg46Ld92WRcvfxm/BIReicZOHEdW9TbGoyMwITAPBgNVHRMBAf8E
BTADAQH/MA4GA1UdDwEB/wQEAwIBBjAKBggqhkjOPQQDAgNIADBFAiATJE8HpvJU
xWtkBRdRv85IOHPxu56Ay86JQBtNPvo7OgIhAOST2NcSwUSSIZTEk1VV73IGEHnl
l1Yhu7U2OCd+ezuB
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIBWDCB/6ADAgECAgIDJzAKBggqhkjOPQQDAjAiMSAwHgYDVQQDDBdOZUZvcmNl
IE9DU1AgQ2hhaW4gUm9vdDAgFw0yMDAxMDEwMDAwMDBaGA8yMDUwMDEwMTAwMDAw
MFowIjEgMB4GA1UEAwwXTmVGb3JjZSBPQ1NQIENoYWluIENBIDcwWTATBgcqhkjO
PQIBBggqhkjOPQMBBwNCAARWC4pR1cvIA0C4E50MaJgpsR3coDYl5VQ7cV3wgXo6
+rS3h/hVDgqQxg46Ld92WRcvfxm/BIReicZOHEdW9TbGoyMwITAPBgNVHRMBAf8E
BTADAQH/MA4GA1UdDwEB/wQEAwIBBjAKBggqhkjOPQQDAgNIADBFAiEAvf0rQKgM
w7zRwD1yzFPWpBeQ7gmfmHRmjA++KKduCsACIAmw9x7XI4fxWZf0R7J3YJvgBcuk
L+imPc/5WnIQQB2T
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIBWTCB/6ADAgECAgIDhDAKBggqhkjOPQQDAjAiMSAwHgYDVQQDDBdOZUZvcmNl
IE9DU1AgQ2hhaW4gUm9vdDAgFw0yMDAxMDEwMDAwMDBaGA8yMDUwMDEwMTAwMDAw
MFowIjEgMB4GA1UEAwwXTmVGb3JjZSBPQ1NQIENoYWluIFJvb3QwWTATBgcqhkjO
PQIBBggqhkjOPQMBBwNCAARWC4pR1cvIA0C4E50MaJgpsR3coDYl5VQ7cV3wgXo6
+rS3h/hVDgqQxg46Ld92WRcvfxm/BIReicZOHEdW9TbGoyMwITAPBgNVHRMBAf8E
BTADAQH/MA4GA1UdDwEB/wQEAwIBBjAKBggqhkjOPQQDAgNJADBGAiEAo5KfA0HM
c8eYFyDpz2peqIhoKrihvaElM1/VTH0ZvvsCIQDUJfSK6SUArUSWJtbSZmLF/I6J
Cz1bhQ77zRU+N1w0UA==
-----END CERTIFICATE-----
)PEM";
    string_view cursor = chain_pem.view();
    vector<byte_vector> certificates;
    while (true) {
        const optional<pem_block> block = pem_decode_next(cursor);
        if (!block) {
            break;
        }
        ASSERT_EQ(block->label, "CERTIFICATE");
        certificates.push_back(block->der);
    }
    ASSERT_EQ(certificates.size(), 9u);
    const optional<byte_vector> chain_der = ocsp_with_certificates("ocsp_thirdparty.der", certificates);
    ASSERT_TRUE(chain_der.has_value());
    const optional<ocsp_response> chain_response = ocsp_response::parse(chain_der->view());
    ASSERT_TRUE(chain_response.has_value());
    const optional<x509_cert> ca7 = x509_cert::parse(certificates[7].view());
    const optional<x509_cert> root = x509_cert::parse(certificates[8].view());
    ASSERT_TRUE(ca7.has_value());
    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(chain_response->verify_signature(*issuer, vector<x509_cert>{*ca7}));
    EXPECT_FALSE(chain_response->verify_signature(*issuer, vector<x509_cert>{*root}));
    EXPECT_FALSE(chain_response->verify_signature(*issuer));
}
