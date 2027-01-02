#ifndef NEFORCE_SRC_NETWORK_SSL_SSL_REVOCATION_HPP__
#define NEFORCE_SRC_NETWORK_SSL_SSL_REVOCATION_HPP__
#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/ocsp.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/memory/memory.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/time/clocks.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

enum class revocation_verdict : uint8_t {
    unavailable,
    good,
    revoked,
    invalid
};

struct revocation_result {
    revocation_verdict verdict{revocation_verdict::unavailable};
    string message;
};

inline bool same_certificate_der(const x509_cert& lhs, const x509_cert& rhs) {
    if (!lhs.is_valid() || !rhs.is_valid()) {
        return false;
    }
    const byte_vector left = lhs.der();
    const byte_vector right = rhs.der();
    return left.size() == right.size() && !left.empty() &&
           memory_compare(left.data(), right.data(), left.size()) == 0;
}

inline optional<x509_cert> find_certificate_issuer(const x509_cert& certificate, const vector<x509_cert>& chain,
                                                   const x509_store& trust_store, const bool allow_self) {
    if (!certificate.is_valid()) {
        return none;
    }
    for (const x509_cert& candidate: chain) {
        if (!candidate.is_valid() || (!allow_self && same_certificate_der(candidate, certificate))) {
            continue;
        }
        if (candidate.subject().equals(certificate.issuer()) && certificate.verify_signature(candidate)) {
            return candidate;
        }
    }
    optional<x509_cert> trusted = trust_store.find_issuer(certificate);
    if (trusted.has_value() && !allow_self && same_certificate_der(*trusted, certificate)) {
        return none;
    }
    return trusted;
}

inline revocation_result evaluate_ocsp_response_for(const ocsp_response& response, const x509_cert& certificate,
                                                    const x509_cert& issuer, const system_clock::time_point now) {
    if (!response.is_valid() || !response.is_successful()) {
        return {revocation_verdict::unavailable, "OCSP response is not successful"};
    }
    if (response.has_contradictory_responses()) {
        return {revocation_verdict::invalid, "OCSP response contains contradictory status entries"};
    }
    if (response.has_unknown_critical_extension()) {
        return {revocation_verdict::invalid, "OCSP response has an unhandled critical extension"};
    }
    const optional<ocsp_single_response> single = response.find_status(certificate, issuer);
    if (!single.has_value()) {
        return {revocation_verdict::unavailable, "OCSP response does not match the certificate"};
    }
    if (!response.verify_signature(issuer)) {
        return {revocation_verdict::invalid, "OCSP response signature verification failed"};
    }
    if (single->has_unknown_critical_extension) {
        return {revocation_verdict::invalid, "OCSP response has an unhandled critical extension"};
    }
    if (!single->is_time_valid(now)) {
        return {revocation_verdict::invalid, "OCSP response has expired"};
    }
    if (single->status == ocsp_certificate_status::revoked) {
        return {revocation_verdict::revoked, "certificate has been revoked by the OCSP responder"};
    }
    if (single->status == ocsp_certificate_status::good) {
        return {revocation_verdict::good, "ok"};
    }
    return {revocation_verdict::unavailable, "OCSP responder does not know the certificate status"};
}

inline revocation_result evaluate_crl_for(const crl& list, const x509_cert& certificate, const x509_cert& issuer,
                                          const system_clock::time_point now) {
    if (!list.is_valid() || list.is_delta() || !list.applies_to(certificate) || !list.issued_by(issuer)) {
        return {revocation_verdict::unavailable, "CRL does not apply to the certificate"};
    }
    if (list.has_unknown_critical_extension()) {
        return {revocation_verdict::invalid, "CRL has an unhandled critical extension"};
    }
    if (!list.verify_signature(issuer)) {
        return {revocation_verdict::invalid, "CRL signature verification failed"};
    }
    if (!list.is_time_valid(now)) {
        return {revocation_verdict::invalid, "CRL has expired"};
    }
    if (!list.covers_all_revocation_reasons()) {
        return {revocation_verdict::invalid, "CRL only covers some revocation reasons"};
    }
    if (list.is_revoked(certificate)) {
        return {revocation_verdict::revoked, "certificate has been revoked by the CRL"};
    }
    return {revocation_verdict::good, "ok"};
}

inline revocation_result evaluate_leaf_revocation(const x509_cert& leaf, const vector<x509_cert>& chain,
                                                  const x509_store& trust_store, const vector<crl>& crls,
                                                  const vector<ocsp_response>& stored_ocsp,
                                                  const vector<ocsp_response>& stapled_ocsp,
                                                  const bool require_revocation, const bool require_stapled,
                                                  const system_clock::time_point now) {
    if (!leaf.is_valid()) {
        return {revocation_verdict::invalid, "leaf certificate is invalid"};
    }
    const optional<x509_cert> issuer = find_certificate_issuer(leaf, chain, trust_store, false);
    if (!issuer.has_value()) {
        if (leaf.subject().equals(leaf.issuer()) && leaf.verify_signature(leaf)) {
            return {revocation_verdict::good, "leaf certificate is a trust anchor"};
        }
        return require_revocation || require_stapled
                       ? revocation_result{revocation_verdict::invalid,
                                           "leaf certificate issuer is unavailable for revocation checking"}
                       : revocation_result{revocation_verdict::unavailable, "revocation issuer unavailable"};
    }

    revocation_result failure;
    bool good_found = false;
    const auto consider = [&failure, &good_found](const revocation_result& result) {
        if (result.verdict == revocation_verdict::good) {
            good_found = true;
        } else if (result.verdict == revocation_verdict::revoked) {
            failure = result;
        } else if (result.verdict == revocation_verdict::invalid && failure.verdict != revocation_verdict::revoked) {
            failure = result;
        }
    };

    for (const ocsp_response& response: stapled_ocsp) {
        consider(evaluate_ocsp_response_for(response, leaf, *issuer, now));
    }
    if (!require_stapled) {
        for (const ocsp_response& response: stored_ocsp) {
            consider(evaluate_ocsp_response_for(response, leaf, *issuer, now));
        }
        for (const crl& list: crls) {
            consider(evaluate_crl_for(list, leaf, *issuer, now));
        }
    }

    if (good_found) {
        return {revocation_verdict::good, "ok"};
    }
    if (failure.verdict == revocation_verdict::revoked) {
        return failure;
    }
    if (failure.verdict == revocation_verdict::invalid) {
        return failure;
    }
    if (require_stapled) {
        return {revocation_verdict::invalid, "required OCSP stapling response for the leaf certificate is missing"};
    }
    if (require_revocation) {
        return {revocation_verdict::invalid, "valid revocation status for the leaf certificate is unavailable"};
    }
    return {revocation_verdict::unavailable, "revocation status unavailable"};
}

inline bool validate_ocsp_response_for_certificate(const ocsp_response& response, const x509_cert& certificate,
                                                   const vector<x509_cert>& chain, const x509_store& trust_store,
                                                   const system_clock::time_point now, bool& revoked) {
    revoked = false;
    const optional<x509_cert> issuer = find_certificate_issuer(certificate, chain, trust_store, true);
    if (!issuer.has_value()) {
        return false;
    }
    const revocation_result result = evaluate_ocsp_response_for(response, certificate, *issuer, now);
    if (result.verdict == revocation_verdict::good) {
        return true;
    }
    if (result.verdict == revocation_verdict::revoked) {
        revoked = true;
        return true;
    }
    return false;
}

inline bool certificate_requires_ocsp_stapling(const x509_cert& certificate) {
    if (!certificate.is_valid()) {
        return false;
    }
    const byte_vector der = certificate.der();
    if (der.empty()) {
        return false;
    }
    constexpr byte_t tls_feature_oid[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x01, 0x18};
    der_reader reader(const_byte_view(der.data(), der.size()));
    asn1_element certificate_sequence;
    if (!reader.next(certificate_sequence) || certificate_sequence.tag != asn1_tag::sequence ||
        !reader.enter(certificate_sequence)) {
        return false;
    }
    asn1_element tbs;
    if (!reader.next(tbs) || tbs.tag != asn1_tag::sequence || !reader.enter(tbs)) {
        return false;
    }
    asn1_element element;
    while (reader.next(element)) {
        if (element.tag_class != asn1_class::context || element.tag_number != 3 || !element.constructed) {
            continue;
        }
        der_reader extensions_reader(element.value);
        asn1_element extensions;
        if (!extensions_reader.next(extensions) || extensions.tag != asn1_tag::sequence ||
            !extensions_reader.enter(extensions)) {
            return false;
        }
        asn1_element extension;
        while (extensions_reader.next(extension)) {
            if (extension.tag != asn1_tag::sequence) {
                return false;
            }
            der_reader extension_reader(extension.raw);
            asn1_element extension_sequence;
            if (!extension_reader.next(extension_sequence) || extension_sequence.tag != asn1_tag::sequence ||
                !extension_reader.enter(extension_sequence)) {
                return false;
            }
            asn1_element extension_oid;
            if (!extension_reader.next(extension_oid) || extension_oid.tag != asn1_tag::oid) {
                return false;
            }
            asn1_element extension_value;
            if (!extension_reader.next(extension_value)) {
                return false;
            }
            if (extension_value.tag == asn1_tag::boolean) {
                if (!extension_reader.next(extension_value)) {
                    return false;
                }
            }
            if (extension_value.tag != asn1_tag::octet_string) {
                return false;
            }
            if (extension_oid.value.size() != sizeof(tls_feature_oid) ||
                memory_compare(extension_oid.value.data(), tls_feature_oid, sizeof(tls_feature_oid)) != 0) {
                continue;
            }
            der_reader features_reader(extension_value.value);
            asn1_element features;
            if (!features_reader.next(features) || features.tag != asn1_tag::sequence ||
                !features_reader.enter(features)) {
                return false;
            }
            asn1_element feature;
            while (features_reader.next(feature)) {
                if (feature.tag != asn1_tag::integer || feature.value.empty() || feature.value.size() > 4) {
                    return false;
                }
                uint32_t value = 0;
                for (const byte_t byte: feature.value) {
                    value = (value << 8) | byte;
                }
                if (value == 5) {
                    return true;
                }
            }
            return false;
        }
        return false;
    }
    return false;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_SRC_NETWORK_SSL_SSL_REVOCATION_HPP__
