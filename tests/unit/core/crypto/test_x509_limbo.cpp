#include <NeForce/core/container/map.hpp>
#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/string/to_string.hpp>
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
        const string text = read_file_at(root, "/thirdparty/x509-limbo/excluded_cases.tsv");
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

    optional<x509_cert> parse_cert(const string& pem) {
        return x509_cert::parse_pem(string_view(pem.data(), pem.size()));
    }

    system_clock::time_point parse_time(const string& text) {
        const string_view value = text.view();
        const string_view date = value.size() >= 19 ? string_view(value.data(), 19) : value;
        return system_clock::from_seconds(timestamp(datetime::parse_ISO8601(date)).second());
    }

    x509_purpose purpose_of(const json_value& test_case) {
        const json_value* values = optional_member(test_case, "extended_key_usage");
        // All included cases use SERVER validation; this is equivalent to the
        // x509-limbo reference harness's build_server_verifier(), which requires
        // serverAuth even when the explicit extended_key_usage constraint is empty.
        if (values == nullptr || !values->is_array() || values->as_array().empty()) {
            return x509_purpose::server_auth;
        }
        bool server_auth = false;
        bool client_auth = false;
        for (const json_value& value: values->as_array()) {
            const string text = as_text(value);
            server_auth = server_auth || text == "serverAuth";
            client_auth = client_auth || text == "clientAuth";
        }
        return server_auth ? x509_purpose::server_auth : client_auth ? x509_purpose::client_auth : x509_purpose::any;
    }

    string peer_name_of(const json_value& test_case) {
        const json_value* peer = optional_member(test_case, "expected_peer_name");
        if (peer == nullptr || peer->is_null()) {
            return {};
        }
        return as_text(member_or_throw(*peer, "value"));
    }

    size_t max_depth_of(const json_value& test_case) {
        const json_value* depth = optional_member(test_case, "max_chain_depth");
        if (depth == nullptr || depth->is_null()) {
            return 256;
        }
        return static_cast<size_t>(test::as_u64(*depth));
    }

    optional<system_clock::time_point> time_of(const json_value& test_case) {
        const json_value* value = optional_member(test_case, "validation_time");
        if (value == nullptr || value->is_null()) {
            return none;
        }
        return parse_time(as_text(*value));
    }

    bool chain_verifies_from_ordered_path(const x509_store& store, vector<x509_cert>& chain,
                                          const vector<x509_cert>& intermediates, const vector<x509_cert>& trusted,
                                          vector<bool>& used, const string_view hostname,
                                          const system_clock::time_point now, const size_t max_depth,
                                          const x509_purpose purpose) {
        const x509_name issuer_name = chain.back().issuer();
        for (const x509_cert& anchor: trusted) {
            if (!issuer_name.equals(anchor.subject()) || !chain.back().verify_signature(anchor)) {
                continue;
            }
            if (store.verify_at(chain, hostname, now, max_depth, purpose).error == x509_verify_error::ok) {
                return true;
            }
        }
        if (chain.size() - 1 >= max_depth) {
            return false;
        }
        for (size_t index = 0; index < intermediates.size(); ++index) {
            if (used[index]) {
                continue;
            }
            const x509_cert& candidate = intermediates[index];
            if (!issuer_name.equals(candidate.subject()) || !chain.back().verify_signature(candidate)) {
                continue;
            }
            used[index] = true;
            chain.push_back(candidate);
            if (chain_verifies_from_ordered_path(store, chain, intermediates, trusted, used, hostname, now, max_depth,
                                                 purpose)) {
                return true;
            }
            chain.pop_back();
            used[index] = false;
        }
        return false;
    }
} // namespace


TEST(X509Limbo, PathValidation) {
    const map<string, string> excluded = load_excluded();
    const fixture vectors("thirdparty/x509-limbo/limbo.json");
    const json_value& root = vectors.root();
    const json_value& cases = member_or_throw(root, "testcases");
    ASSERT_TRUE(cases.is_array());
    ASSERT_GT(cases.as_array().size(), 9000U);

    const system_clock::time_point default_time = parse_time("2027-01-01T00:00:00");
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
        const string id = as_text(member_or_throw(test_case, "id"));
        if (excluded.find(id) != excluded.end()) {
            ++excluded_seen;
            continue;
        }
        if (as_text(member_or_throw(test_case, "validation_kind")) != "SERVER") {
            record_failure(id + ": non-SERVER case was not excluded");
            continue;
        }
        const bool expected = as_text(member_or_throw(test_case, "expected_result")) == "SUCCESS";
        ++checked;
        x509_store store;
        bool parsed = true;
        vector<x509_cert> trusted;
        for (const json_value& pem: member_or_throw(test_case, "trusted_certs").as_array()) {
            const optional<x509_cert> certificate = parse_cert(as_text(pem));
            if (!certificate) {
                if (expected) {
                    record_failure(id + ": trusted certificate did not parse");
                }
                parsed = false;
                break;
            }
            trusted.push_back(*certificate);
            store.add_certificate(*certificate);
        }
        if (!parsed) {
            continue;
        }
        vector<x509_cert> chain;
        vector<x509_cert> intermediates;
        const optional<x509_cert> leaf = parse_cert(as_text(member_or_throw(test_case, "peer_certificate")));
        if (!leaf) {
            if (expected) {
                record_failure(id + ": leaf certificate did not parse");
            }
            continue;
        }
        chain.push_back(*leaf);
        for (const json_value& pem: member_or_throw(test_case, "untrusted_intermediates").as_array()) {
            const optional<x509_cert> certificate = parse_cert(as_text(pem));
            if (!certificate) {
                if (expected) {
                    record_failure(id + ": intermediate certificate did not parse");
                }
                parsed = false;
                break;
            }
            intermediates.push_back(*certificate);
            chain.push_back(*certificate);
        }
        if (!parsed) {
            continue;
        }
        for (const json_value& pem: member_or_throw(test_case, "crls").as_array()) {
            const string text = as_text(pem);
            const optional<crl> list = crl::parse_pem(string_view(text.data(), text.size()));
            if (!list) {
                if (expected) {
                    record_failure(id + ": CRL did not parse");
                }
                parsed = false;
                break;
            }
            store.add_crl(*list);
        }
        if (!parsed) {
            continue;
        }
        store.set_revocation_mode(x509_revocation_mode::strict);
        const optional<system_clock::time_point> case_time = time_of(test_case);
        const system_clock::time_point now = case_time ? *case_time : default_time;
        const string hostname = peer_name_of(test_case);
        const size_t max_depth = max_depth_of(test_case);
        const x509_purpose purpose = purpose_of(test_case);
        const string_view hostname_view(hostname.data(), hostname.size());
        const x509_verify_result result = store.verify_at(chain, hostname_view, now, max_depth, purpose);
        bool actual = result.error == x509_verify_error::ok;
        if (expected && !actual) {
            vector<x509_cert> ordered;
            ordered.push_back(*leaf);
            vector<bool> used(intermediates.size(), false);
            actual = chain_verifies_from_ordered_path(store, ordered, intermediates, trusted, used, hostname_view, now,
                                                      max_depth, purpose);
        }
        if (actual != expected) {
            record_failure(id + ": expected " + (expected ? "SUCCESS" : "FAILURE") + ", got " +
                           (actual ? "SUCCESS" : "FAILURE") + " (" + result.message + ")");
        }
    }
    EXPECT_EQ(excluded_seen, excluded.size());
    EXPECT_EQ(checked, 9587U);
    EXPECT_EQ(failures, 0U) << "x509-limbo mismatches";
}
