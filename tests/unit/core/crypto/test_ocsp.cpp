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
