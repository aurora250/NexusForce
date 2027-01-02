#include <NeForce/core/container/map.hpp>
#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <helper/vector_fixture.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    using test::as_text;
    using test::fixture;
    using test::member_or_throw;
    using test::optional_member;

    string read_file_at(const string& root, const string& relative) { return test::read_text(root + relative); }

    map<string, string> load_excluded() {
        static const string root = test::fixture_root();
        const string text = read_file_at(root, "/thirdparty/pkits/excluded_cases.tsv");
        map<string, string> result;
        for (const string& line: text.split_line(false)) {
            if (line.empty() || line[0] == '#') {
                continue;
            }
            const size_t separator = line.find('\t');
            if (separator == string::npos) {
                continue;
            }
            result[line.substr(0, separator)] = line.substr(separator + 1);
        }
        return result;
    }

    optional<x509_cert> parse_der_cert(const byte_vector& der) { return x509_cert::parse(der.view()); }

    system_clock::time_point fixed_time() {
        const datetime value = datetime::parse_ISO8601("2027-01-01T00:00:00");
        return system_clock::from_seconds(timestamp(value).second());
    }

    x509_revocation_mode revocation_mode_of(const string& name) {
        if (name.find("4.4.") == 0 || name.find("4.5.") == 0 || name.find("4.14.") == 0 || name.find("4.15.") == 0) {
            return x509_revocation_mode::require;
        }
        return x509_revocation_mode::strict;
    }

    byte_vector load_binary(const string& root, const string& relative) {
        const string text = read_file_at(root, relative);
        return byte_vector(reinterpret_cast<const byte_t*>(text.data()),
                           reinterpret_cast<const byte_t*>(text.data()) + text.size());
    }
} // namespace


TEST(X509Pkits, PathValidation) {
    static const string root_path = test::fixture_root() + "/thirdparty/pkits/";
    const map<string, string> excluded = load_excluded();
    const fixture vectors("thirdparty/pkits/vectors.json");
    const json_value& cases = vectors.root();
    ASSERT_TRUE(cases.is_array());
    ASSERT_GT(cases.as_array().size(), 240U);
    const system_clock::time_point now = fixed_time();
    size_t checked = 0;
    size_t excluded_seen = 0;
    size_t failures = 0;
    auto record_failure = [&failures](const string& detail) {
        ++failures;
        if (failures <= 30) {
            ADD_FAILURE() << detail.data();
        }
    };
    for (const json_value& test_case: cases.as_array()) {
        const string name = as_text(member_or_throw(test_case, "Name"));
        if (excluded.find(name) != excluded.end()) {
            ++excluded_seen;
            continue;
        }
        const bool expected = member_or_throw(test_case, "ShouldValidate").as_bool().get_value();
        ++checked;
        const json_value& cert_names = member_or_throw(test_case, "CertPath");
        if (!cert_names.is_array() || cert_names.as_array().empty()) {
            if (expected) {
                record_failure(name + ": empty certificate path");
            }
            continue;
        }
        vector<x509_cert> chain;
        bool parsed = true;
        optional<x509_cert> trust_anchor;
        for (const json_value& cert_name: cert_names.as_array()) {
            const byte_vector der = load_binary(root_path, "certs/" + as_text(cert_name));
            const optional<x509_cert> cert = parse_der_cert(der);
            if (!cert) {
                if (expected) {
                    record_failure(name + ": certificate did not parse: " + as_text(cert_name));
                }
                parsed = false;
                break;
            }
            if (!trust_anchor) {
                trust_anchor = *cert;
            } else {
                chain.push_back(*cert);
            }
        }
        if (!parsed || !trust_anchor) {
            continue;
        }
        vector<x509_cert> ordered;
        ordered.reserve(chain.size());
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            ordered.push_back(*it);
        }
        x509_store store;
        store.add_certificate(*trust_anchor);
        store.set_revocation_mode(revocation_mode_of(name));
        for (const json_value& crl_name: member_or_throw(test_case, "CRLPath").as_array()) {
            const byte_vector der = load_binary(root_path, "crls/" + as_text(crl_name));
            const optional<crl> list = crl::parse(der.view());
            if (!list) {
                if (expected) {
                    record_failure(name + ": CRL did not parse: " + as_text(crl_name));
                }
                parsed = false;
                break;
            }
            store.add_crl(*list);
        }
        if (!parsed) {
            continue;
        }
        const x509_verify_result result = store.verify_at(ordered, string_view{}, now, 256, x509_purpose::any);
        const bool actual = result.error == x509_verify_error::ok;
        if (actual != expected) {
            record_failure(name + ": expected " + (expected ? "valid" : "invalid") + ", got " +
                           (actual ? "valid" : "invalid") + " (" + result.message + ")");
        }
    }
    EXPECT_EQ(excluded_seen, excluded.size());
    EXPECT_EQ(checked, 136U);
    EXPECT_EQ(failures, 0U) << "PKITS mismatches";
}
