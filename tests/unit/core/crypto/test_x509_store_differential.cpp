#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/ocsp.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <gtest/gtest.h>
#include "vec_crypto_util.hpp"
using namespace neforce;

namespace {
    constexpr string_view base = "tests/resource/vectors/x509/";

    optional<byte_vector> read_fixture(const string& relative) {
        byte_vector data;
        if (!veccrypto::read_binary(string(base) + relative, data)) {
            return none;
        }
        return data;
    }

    optional<x509_cert> load_cert(const string& name) {
        const optional<byte_vector> data = read_fixture("certs/" + name + ".der");
        if (!data) {
            return none;
        }
        return x509_cert::parse(data->view());
    }

    optional<crl> load_crl(const string& name) {
        const optional<byte_vector> data = read_fixture("crl/" + name + ".der");
        if (!data) {
            return none;
        }
        return crl::parse(data->view());
    }

    optional<ocsp_response> load_ocsp(const string& name) {
        const optional<byte_vector> data = read_fixture("ocsp/" + name + ".der");
        if (!data) {
            return none;
        }
        return ocsp_response::parse(data->view());
    }

    bool load_store_file(x509_store& store, const string& relative) {
        const string text = string(base) + relative;
        const path candidate(text);
        return store.load_file(candidate);
    }

    bool load_store_crl(x509_store& store, const string& relative) {
        const string text = string(base) + relative;
        const path candidate(text);
        return store.load_crl_file(candidate);
    }

    bool load_store_ocsp(x509_store& store, const string& relative) {
        const string text = string(base) + relative;
        const path candidate(text);
        return store.load_ocsp_response_file(candidate);
    }

    x509_purpose parse_purpose(const string& name) {
        if (name == "server") {
            return x509_purpose::server_auth;
        }
        if (name == "client") {
            return x509_purpose::client_auth;
        }
        return x509_purpose::any;
    }

    void add_chain_certificate(x509_store& store, const string& name, vector<x509_cert>& chain) {
        const optional<x509_cert> cert = load_cert(name);
        ASSERT_TRUE(cert.has_value()) << name.data();
        chain.push_back(*cert);
    }

    x509_verify_error run_case(const veccrypto::table_row& row) {
        x509_store store;
        const optional<x509_cert> root = load_cert(row.at(1));
        EXPECT_TRUE(root.has_value()) << row.at(1).data();
        if (!root) {
            return x509_verify_error::untrusted_root;
        }
        store.add_certificate(*root);
        vector<x509_cert> chain;
        add_chain_certificate(store, row.at(3), chain);
        vector<string> intermediates;
        {
            string text = row.at(2);
            size_t start = 0;
            while (start <= text.size()) {
                const size_t comma = text.find(',', start);
                const string item = text.substr(start, comma == string::npos ? string::npos : comma - start);
                if (!item.empty()) {
                    intermediates.push_back(item);
                }
                if (comma == string::npos) {
                    break;
                }
                start = comma + 1;
            }
        }
        for (const string& name: intermediates) {
            add_chain_certificate(store, name, chain);
        }
        {
            string text = row.at(7);
            size_t start = 0;
            while (start < text.size()) {
                const size_t comma = text.find(',', start);
                const string item = text.substr(start, comma == string::npos ? string::npos : comma - start);
                if (!item.empty()) {
                    const optional<crl> list = load_crl(item);
                    EXPECT_TRUE(list.has_value()) << item.data();
                    if (list) {
                        store.add_crl(*list);
                    }
                }
                if (comma == string::npos) {
                    break;
                }
                start = comma + 1;
            }
        }
        {
            string text = row.at(8);
            size_t start = 0;
            while (start < text.size()) {
                const size_t comma = text.find(',', start);
                const string item = text.substr(start, comma == string::npos ? string::npos : comma - start);
                if (!item.empty()) {
                    const optional<ocsp_response> response = load_ocsp(item);
                    EXPECT_TRUE(response.has_value()) << item.data();
                    if (response) {
                        store.add_ocsp_response(*response);
                    }
                }
                if (comma == string::npos) {
                    break;
                }
                start = comma + 1;
            }
        }
        store.set_revocation_mode(row.at(9) == "strict" ? x509_revocation_mode::strict
                                                        : x509_revocation_mode::best_effort);
        const string& hostname = row.at(4);
        const x509_verify_result result =
                store.verify(chain, string_view(hostname.data(), hostname.size()),
                             static_cast<size_t>(to_uint64(row.at(5).view())), parse_purpose(row.at(6)));
        return result.error;
    }
} // namespace


TEST(X509StoreDifferentialTest, PythonGeneratedChainMatrix) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/x509/chains.tsv");
    ASSERT_FALSE(rows.empty());
    size_t ok_count = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(0).data());
        const x509_verify_error expected = static_cast<x509_verify_error>(to_uint64(row.at(10).view()));
        const x509_verify_error actual = run_case(row);
        EXPECT_EQ(static_cast<size_t>(actual), static_cast<size_t>(expected));
        if (expected == x509_verify_error::ok) {
            ++ok_count;
        }
    }
    EXPECT_GT(ok_count, 10U);
}

TEST(X509StoreDifferentialTest, PythonGeneratedRevocationMatrix) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/x509/store_cases.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(0).data());
        const x509_verify_error expected = static_cast<x509_verify_error>(to_uint64(row.at(10).view()));
        const x509_verify_error actual = run_case(row);
        EXPECT_EQ(static_cast<size_t>(actual), static_cast<size_t>(expected));
    }
}

TEST(X509StoreDifferentialTest, DocumentedOcspGoodPrecedenceOverCrl) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/x509/store_cases.tsv");
    for (const veccrypto::table_row& row: rows) {
        if (row.at(0) != "ocsp_against_crl") {
            continue;
        }
        EXPECT_EQ(static_cast<size_t>(run_case(row)), static_cast<size_t>(x509_verify_error::revoked));
    }
}

TEST(X509StoreDifferentialTest, LoadsCertificateCrlAndOcspFiles) {
    x509_store store;
    const optional<x509_cert> root = load_cert("root_rsa");
    ASSERT_TRUE(root.has_value());
    store.add_certificate(*root);
    EXPECT_EQ(store.size(), 1U);
    EXPECT_TRUE(load_store_file(store, "certs/leaf_ok.der"));
    EXPECT_EQ(store.size(), 2U);
    EXPECT_TRUE(load_store_crl(store, "crl/crl_leaf_revoked.der"));
    EXPECT_EQ(store.crl_count(), 1U);
    EXPECT_TRUE(load_store_ocsp(store, "ocsp/ocsp_good_sha256.der"));
    EXPECT_EQ(store.ocsp_response_count(), 1U);
    EXPECT_FALSE(load_store_crl(store, "crl/missing.der"));
    EXPECT_FALSE(load_store_ocsp(store, "ocsp/missing.der"));
    EXPECT_FALSE(load_store_file(store, "certs/missing.der"));
    EXPECT_EQ(store.crl_count(), 1U);
    EXPECT_EQ(store.ocsp_response_count(), 1U);
}

TEST(CrlDifferentialTest, PythonGeneratedCertificateLists) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/x509/crl/crls.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(0).data());
        const optional<crl> list = load_crl(row.at(0));
        ASSERT_TRUE(list.has_value());
        EXPECT_TRUE(list->is_valid());
        const optional<x509_cert> issuer = load_cert(row.at(1));
        ASSERT_TRUE(issuer.has_value());
        EXPECT_TRUE(list->issued_by(*issuer));
        EXPECT_EQ(list->has_unknown_critical_extension(), row.at(3) == "1");
        EXPECT_EQ(list->is_delta(), row.at(4) == "1");
        EXPECT_EQ(list->is_time_valid(system_clock::now()), row.at(5) == "1");
        EXPECT_EQ(list->verify_signature(*issuer), row.at(6) == "1");
        if (!row.at(2).empty()) {
            EXPECT_TRUE(list->is_revoked(row.at(2).view()));
            EXPECT_EQ(list->revoked_count(), 1U);
        } else {
            EXPECT_EQ(list->revoked_count(), 0U);
        }
        const byte_vector der = list->der();
        EXPECT_FALSE(der.empty());
        const string pem = pem_encode(string_view("X509 CRL"), der.view());
        const optional<crl> from_pem = crl::parse_pem(string_view(pem.data(), pem.size()));
        ASSERT_TRUE(from_pem.has_value());
        EXPECT_EQ(veccrypto::to_hex(from_pem->der()), veccrypto::to_hex(der));
        const optional<byte_vector> data = read_fixture("crl/" + row.at(0) + ".der");
        ASSERT_TRUE(data.has_value());
        EXPECT_FALSE(crl::parse(const_byte_view(data->data(), data->size() - 5)).has_value());
        byte_vector trailing = *data;
        trailing.push_back(0x00);
        EXPECT_FALSE(crl::parse(trailing.view()).has_value());
    }
}

TEST(OcspDifferentialTest, PythonGeneratedResponses) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/x509/ocsp/responses.tsv");
    ASSERT_FALSE(rows.empty());
    const optional<x509_cert> leaf = load_cert("leaf_ok");
    const optional<x509_cert> issuer = load_cert("inter_a");
    ASSERT_TRUE(leaf && issuer);
    size_t matched = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(0).data());
        const optional<ocsp_response> response = load_ocsp(row.at(0));
        ASSERT_TRUE(response.has_value());
        EXPECT_TRUE(response->is_valid());
        EXPECT_EQ(response->is_successful(), row.at(1) == "1");
        const optional<ocsp_single_response> single = response->find_status(*leaf, *issuer);
        EXPECT_EQ(single.has_value(), row.at(4) == "1");
        if (single) {
            ++matched;
            const size_t status = static_cast<size_t>(single->status);
            if (row.at(0) == "ocsp_revoked_sha256") {
                EXPECT_EQ(status, 1U);
                EXPECT_TRUE(single->has_revocation_time);
                EXPECT_EQ(single->revocation_reason, 1U);
            } else if (row.at(0) == "ocsp_unknown_sha256") {
                EXPECT_EQ(status, 2U);
            } else {
                EXPECT_EQ(status, 0U);
            }
        }
        const bool expected_signature = row.at(1) == "1" && row.at(5) != "1";
        EXPECT_EQ(response->verify_signature(*issuer), expected_signature);
        const byte_vector der = response->der();
        const string pem = pem_encode(string_view("OCSP RESPONSE"), der.view());
        const optional<ocsp_response> from_pem = ocsp_response::parse_pem(string_view(pem.data(), pem.size()));
        ASSERT_TRUE(from_pem.has_value());
        EXPECT_EQ(veccrypto::to_hex(from_pem->der()), veccrypto::to_hex(der));
        EXPECT_FALSE(ocsp_response::parse(const_byte_view(der.data(), der.size() - 3)).has_value());
        byte_vector trailing = der;
        trailing.push_back(0x00);
        EXPECT_FALSE(ocsp_response::parse(trailing.view()).has_value());
    }
    EXPECT_GT(matched, 6U);
    EXPECT_FALSE(ocsp_response::parse(const_byte_view()).has_value());
    const ocsp_response empty;
    EXPECT_FALSE(empty.is_valid());
    EXPECT_FALSE(empty.is_successful());
}

TEST(OcspDifferentialTest, DelegatedResponderCertificatesAreEmbedded) {
    const optional<ocsp_response> delegated = load_ocsp("ocsp_delegated_name");
    const optional<ocsp_response> by_key = load_ocsp("ocsp_delegated_key");
    ASSERT_TRUE(delegated && by_key);
    EXPECT_EQ(delegated->responder_id_type(), ocsp_responder_id_type::by_name);
    EXPECT_EQ(by_key->responder_id_type(), ocsp_responder_id_type::by_key);
    EXPECT_FALSE(delegated->responder_name().empty());
    EXPECT_FALSE(by_key->responder_key_hash().empty());
    EXPECT_TRUE(delegated->responder_key_hash().empty());
    EXPECT_TRUE(by_key->responder_name().empty());
    EXPECT_EQ(delegated->certificates().size(), 1U);
    EXPECT_EQ(by_key->certificates().size(), 1U);
    const vector<ocsp_single_response> singles = delegated->responses();
    ASSERT_EQ(singles.size(), 1U);
    EXPECT_NE(delegated->produced_at().since_epoch().count(), 0);
    EXPECT_FALSE(delegated->has_unknown_critical_extension());
}
