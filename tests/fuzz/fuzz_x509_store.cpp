#include "fuzz_support.hpp"
#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/ocsp.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
using namespace neforce;

namespace {
    struct fixtures {
        bool ready{false};
        x509_cert root;
        x509_cert intermediate;
        x509_cert leaf;
        x509_cert forged;
        crl revoked_crl;
        ocsp_response good_ocsp;
        ocsp_response revoked_ocsp;
    };

    bool load_fixture_cert(const char* relative, x509_cert& output) {
        byte_vector data;
        if (!neforce_fuzz::read_resource(relative, data)) {
            return false;
        }
        const optional<x509_cert> parsed = x509_cert::parse(const_byte_view(data.data(), data.size()));
        if (!parsed) {
            return false;
        }
        output = *parsed;
        return true;
    }

    bool load_fixture_crl(const char* relative, crl& output) {
        byte_vector data;
        if (!neforce_fuzz::read_resource(relative, data)) {
            return false;
        }
        const optional<crl> parsed = crl::parse(const_byte_view(data.data(), data.size()));
        if (!parsed) {
            return false;
        }
        output = *parsed;
        return true;
    }

    bool load_fixture_ocsp(const char* relative, ocsp_response& output) {
        byte_vector data;
        if (!neforce_fuzz::read_resource(relative, data)) {
            return false;
        }
        const optional<ocsp_response> parsed = ocsp_response::parse(const_byte_view(data.data(), data.size()));
        if (!parsed) {
            return false;
        }
        output = *parsed;
        return true;
    }

    bool verify_chain(const x509_store& store, const vector<x509_cert>& chain, const string_view hostname,
                      const x509_purpose purpose) {
        const x509_verify_result result = store.verify(chain, hostname, 8, purpose);
        return static_cast<bool>(result);
    }

    bool validate_fixtures(const fixtures& value) {
        x509_store store;
        store.add_certificate(value.root);
        vector<x509_cert> chain;
        chain.push_back(value.leaf);
        chain.push_back(value.intermediate);
        if (!verify_chain(store, chain, "www.example.com", x509_purpose::server_auth)) {
            return false;
        }
        vector<x509_cert> forged_chain;
        forged_chain.push_back(value.forged);
        forged_chain.push_back(value.intermediate);
        if (verify_chain(store, forged_chain, "www.example.com", x509_purpose::server_auth)) {
            return false;
        }
        x509_store revoked_store = store;
        revoked_store.add_crl(value.revoked_crl);
        revoked_store.set_revocation_mode(x509_revocation_mode::strict);
        if (verify_chain(revoked_store, chain, string_view(), x509_purpose::any)) {
            return false;
        }
        x509_store good_ocsp_store = store;
        good_ocsp_store.add_ocsp_response(value.good_ocsp);
        good_ocsp_store.set_revocation_mode(x509_revocation_mode::strict);
        if (!verify_chain(good_ocsp_store, chain, string_view(), x509_purpose::any)) {
            return false;
        }
        x509_store revoked_ocsp_store = store;
        revoked_ocsp_store.add_ocsp_response(value.revoked_ocsp);
        revoked_ocsp_store.set_revocation_mode(x509_revocation_mode::strict);
        if (verify_chain(revoked_ocsp_store, chain, string_view(), x509_purpose::any)) {
            return false;
        }
        return true;
    }

    const fixtures& get_fixtures() {
        static fixtures value;
        static const bool loaded = [&]() {
            value.ready = load_fixture_cert("vectors/x509/certs/root_rsa.der", value.root) &&
                          load_fixture_cert("vectors/x509/certs/inter_a.der", value.intermediate) &&
                          load_fixture_cert("vectors/x509/certs/leaf_ok.der", value.leaf) &&
                          load_fixture_cert("vectors/x509/certs/leaf_forged.der", value.forged) &&
                          load_fixture_crl("vectors/x509/crl/crl_leaf_revoked.der", value.revoked_crl) &&
                          load_fixture_ocsp("vectors/x509/ocsp/ocsp_good_sha256.der", value.good_ocsp) &&
                          load_fixture_ocsp("vectors/x509/ocsp/ocsp_revoked_sha256.der", value.revoked_ocsp);
            return value.ready;
        }();
        if (!loaded) {
            std::fprintf(stderr, "fuzz_x509_store: required X.509/CRL/OCSP fixtures are unavailable\n");
            ::abort();
        }
        static const bool valid = validate_fixtures(value);
        if (!valid) {
            std::fprintf(stderr, "fuzz_x509_store: fixture verdict invariants failed\n");
            ::abort();
        }
        return value;
    }
} // namespace


NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size == 0 || size > 1u << 20) {
        return 0;
    }
    const fixtures& value = get_fixtures();
    const const_byte_view der(reinterpret_cast<const byte_t*>(data), size);
    try {
        if (const optional<x509_cert> certificate = x509_cert::parse(der)) {
            x509_store store;
            store.add_certificate(value.root);
            vector<x509_cert> leaf_chain;
            leaf_chain.push_back(*certificate);
            leaf_chain.push_back(value.intermediate);
            (void) verify_chain(store, leaf_chain, "www.example.com", x509_purpose::server_auth);
            vector<x509_cert> intermediate_chain;
            intermediate_chain.push_back(value.leaf);
            intermediate_chain.push_back(*certificate);
            (void) verify_chain(store, intermediate_chain, "www.example.com", x509_purpose::server_auth);
            (void) certificate->dns_names();
            (void) certificate->ip_addresses();
            (void) certificate->email_addresses();
            (void) certificate->uri_names();
            (void) certificate->has_unknown_critical_extension();
            (void) certificate->has_name_constraints();
            return 0;
        }
        if (const optional<crl> list = crl::parse(der)) {
            x509_store store;
            store.add_certificate(value.root);
            store.add_crl(*list);
            store.set_revocation_mode(x509_revocation_mode::strict);
            vector<x509_cert> chain;
            chain.push_back(value.leaf);
            chain.push_back(value.intermediate);
            (void) verify_chain(store, chain, string_view(), x509_purpose::any);
            (void) list->verify_signature(value.intermediate);
            (void) list->issued_by(value.intermediate);
            (void) list->revoked_count();
            (void) list->extensions();
            return 0;
        }
        if (const optional<ocsp_response> response = ocsp_response::parse(der)) {
            x509_store store;
            store.add_certificate(value.root);
            store.add_ocsp_response(*response);
            store.set_revocation_mode(x509_revocation_mode::strict);
            vector<x509_cert> chain;
            chain.push_back(value.leaf);
            chain.push_back(value.intermediate);
            (void) verify_chain(store, chain, string_view(), x509_purpose::any);
            (void) store.verify_ocsp_response_signature(*response, value.intermediate);
            (void) response->is_successful();
            (void) response->certificates();
            return 0;
        }
    } catch (...) {
    }
    return 0;
}
