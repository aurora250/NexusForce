#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path_tree.hpp>
#include "crypto_internal.hpp"
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <wincrypt.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bool is_ip_literal(const string_view value) {
        const string_view host = inner::trim_trailing_dot(value);
        if (host.empty()) {
            return false;
        }
        bool has_colon = false;
        for (size_t i = 0; i < host.size(); ++i) {
            const char c = host[i];
            if (c == ':') {
                has_colon = true;
            }
        }
        if (has_colon) {
            for (size_t i = 0; i < host.size(); ++i) {
                const char c = host[i];
                const bool hex = is_xdigit(c);
                if (!hex && c != ':' && c != '.') {
                    return false;
                }
            }
            return true;
        }
        size_t dots = 0;
        for (size_t i = 0; i < host.size(); ++i) {
            const char c = host[i];
            if (c == '.') {
                ++dots;
            } else if (c < '0' || c > '9') {
                return false;
            }
        }
        return dots == 3;
    }

    bool dns_matches(const string_view hostname_value, const string_view pattern_value) {
        const string_view hostname = inner::trim_trailing_dot(hostname_value);
        const string_view pattern = inner::trim_trailing_dot(pattern_value);
        if (hostname.empty() || pattern.empty()) {
            return false;
        }
        const size_t star = pattern.find('*');
        if (star == string_view::npos) {
            return hostname.compare_ignore_case(pattern) == 0;
        }
        // A wildcard is only accepted as the complete left-most label and must be followed by at least
        // two labels (RFC 6125 section 6.4.3); this rejects overly broad names such as "*.com".
        if (star != 0 || pattern.size() < 5 || pattern[1] != '.') {
            return false;
        }
        const string_view suffix = pattern.substr(1);
        if (suffix.size() < 3 || suffix.back() == '.') {
            return false;
        }
        if (suffix.find('.', 1) == string_view::npos) {
            return false;
        }
        if (hostname.size() <= suffix.size()) {
            return false;
        }
        const string_view tail = hostname.substr(hostname.size() - suffix.size());
        if (tail.compare_ignore_case(suffix) != 0) {
            return false;
        }
        const string_view prefix = hostname.substr(0, hostname.size() - suffix.size());
        return !prefix.empty() && prefix.find('.') == string_view::npos;
    }

    x509_verify_result make_result(const x509_verify_error error, string_view message) {
        x509_verify_result result;
        result.error = error;
        result.message = message;
        return result;
    }

    x509_verify_result check_hostname(const x509_cert& leaf, const string_view hostname) {
        if (hostname.empty()) {
            return make_result(x509_verify_error::ok, "ok");
        }
        const string_view host = inner::trim_trailing_dot(hostname);
        const vector<string> dns = leaf.dns_names();
        const vector<string> ips = leaf.ip_addresses();
        if (is_ip_literal(host)) {
            for (const string& address: ips) {
                if (address.compare_ignore_case(host) == 0) {
                    return make_result(x509_verify_error::ok, "ok");
                }
            }
            return make_result(x509_verify_error::hostname_mismatch, "IP address is not present in subjectAltName");
        }
        for (const string& name: dns) {
            if (dns_matches(host, name.view())) {
                return make_result(x509_verify_error::ok, "ok");
            }
        }
        // RFC 6125 section 6.4.4 deprecates the commonName fallback.
        // Only subjectAltName dNSName entries are considered for hostname verification.
        return make_result(x509_verify_error::hostname_mismatch, "certificate is not valid for the requested hostname");
    }

    bool is_trusted(const vector<x509_cert>& certificates, const x509_cert& certificate) {
        for (const x509_cert& trusted: certificates) {
            if (inner::same_der(trusted, certificate)) {
                return true;
            }
        }
        return false;
    }

    bool load_file_into(x509_store& store, path path_value, x509_load_statistics* statistics) {
        file input;
        if (!input.open(move(path_value), false, file_access::read)) {
            if (statistics != nullptr) {
                ++statistics->file_errors;
                statistics->complete = false;
            }
            return false;
        }
        string content = input.read_binary();
        if (content.empty()) {
            if (statistics != nullptr) {
                ++statistics->file_errors;
                statistics->complete = false;
            }
            return false;
        }
        const inner::scrub_guard content_guard(content.data(), content.size());
        size_t loaded = 0;
        const string_view text(content.view());
        if (text.contains("-----BEGIN ")) {
            string_view cursor = text;
            while (!cursor.empty()) {
                const size_t previous = cursor.size();
                const optional<pem_block> block = pem_decode_next(cursor);
                if (block) {
                    if (block->label == "CERTIFICATE") {
                        if (statistics != nullptr) {
                            ++statistics->certificates_seen;
                        }
                        const optional<x509_cert> certificate =
                                x509_cert::parse(const_byte_view(block->der.data(), block->der.size()));
                        if (certificate) {
                            store.add_certificate(*certificate);
                            ++loaded;
                            if (statistics != nullptr) {
                                ++statistics->loaded;
                            }
                        } else if (statistics != nullptr) {
                            ++statistics->parse_failures;
                        }
                    }
                    continue;
                }
                if (cursor.size() >= previous) {
                    break;
                }
            }
        } else {
            if (statistics != nullptr) {
                ++statistics->certificates_seen;
            }
            const optional<x509_cert> certificate =
                    x509_cert::parse(const_byte_view(reinterpret_cast<const byte_t*>(content.data()), content.size()));
            if (certificate) {
                store.add_certificate(*certificate);
                ++loaded;
                if (statistics != nullptr) {
                    ++statistics->loaded;
                }
            } else if (statistics != nullptr) {
                ++statistics->parse_failures;
            }
        }
        return loaded != 0;
    }

    x509_verify_result evaluate_revocation(const vector<crl>& crls, const vector<ocsp_response>& responses,
                                           const vector<x509_cert>& signers,
                                           const vector<x509_cert>& trusted_responders, const x509_revocation_mode mode,
                                           const bool require_proof, const x509_cert& certificate,
                                           const x509_cert& issuer, const system_clock::time_point now) {
        const bool strict = mode == x509_revocation_mode::strict || mode == x509_revocation_mode::require;
        bool ocsp_matched = false;
        bool ocsp_good = false;
        auto ocsp_failure = x509_verify_error::ok;
        string_view ocsp_failure_message = "ok";
        for (const ocsp_response& response: responses) {
            if (!response.is_successful()) {
                continue;
            }
            if (response.has_contradictory_responses()) {
                // RFC 6960 responses that assert conflicting statuses for one CertID are unusable;
                // selecting either entry would let an attacker choose the favourable verdict.
                return make_result(x509_verify_error::invalid_chain,
                                   "OCSP response contains contradictory status entries");
            }
            const optional<ocsp_single_response> single = response.find_status(certificate, issuer);
            if (!single) {
                continue;
            }
            ocsp_matched = true;
            bool signature_valid = response.verify_signature(issuer);
            if (!signature_valid && !trusted_responders.empty()) {
                signature_valid = response.verify_signature(issuer, trusted_responders);
            }
            if (!signature_valid) {
                if (ocsp_failure == x509_verify_error::ok) {
                    ocsp_failure = x509_verify_error::bad_signature;
                    ocsp_failure_message = "OCSP response signature verification failed";
                }
                continue;
            }
            if (response.has_unknown_critical_extension() || single->has_unknown_critical_extension) {
                if (ocsp_failure == x509_verify_error::ok) {
                    ocsp_failure = x509_verify_error::invalid_chain;
                    ocsp_failure_message = "OCSP response has an unhandled critical extension";
                }
                continue;
            }
            if (single->status == ocsp_certificate_status::revoked) {
                return make_result(x509_verify_error::revoked, "certificate has been revoked by the OCSP responder");
            }
            if (single->status == ocsp_certificate_status::good) {
                if (single->is_time_valid(now)) {
                    ocsp_good = true;
                } else if (ocsp_failure == x509_verify_error::ok) {
                    ocsp_failure = x509_verify_error::expired;
                    ocsp_failure_message = "OCSP response has expired";
                }
                continue;
            }
            // A definitive "unknown" answer cannot prove non-revocation; fall back to CRL.
            if (ocsp_failure == x509_verify_error::ok) {
                ocsp_failure = x509_verify_error::invalid_chain;
                ocsp_failure_message = "OCSP responder does not know the certificate status";
            }
        }

        bool crl_matched = false;
        bool crl_usable = false;
        bool merged_result_known = false;
        bool delta_unusable = false;
        auto crl_failure = x509_verify_error::ok;
        string_view crl_failure_message = "ok";
        auto note_crl_failure = [&crl_failure, &crl_failure_message](const x509_verify_error error,
                                                                     string_view message) {
            if (crl_failure == x509_verify_error::ok) {
                crl_failure = error;
                crl_failure_message = message;
            }
        };
        auto find_verified_signer = [&signers](const crl& list) -> const x509_cert* {
            for (const x509_cert& candidate: signers) {
                if (candidate.is_valid() && candidate.subject().to_string() == list.issuer_name() &&
                    list.verify_signature(candidate)) {
                    return &candidate;
                }
            }
            return nullptr;
        };

        auto crl_issuer_matches = [](const x509_cert& certificate, const crl& list) -> bool {
            const vector<byte_vector>& names = x509_cert_access::crl_issuer_directory_names(certificate);
            const const_byte_view crl_issuer = list.issuer_der();
            for (const byte_vector& name: names) {
                if (inner::distinguished_name_equal(name.view(), crl_issuer)) {
                    return true;
                }
            }
            return false;
        };

        vector<const crl*> bases;
        vector<const crl*> deltas;
        for (const crl& list: crls) {
            if (!list.applies_to(certificate)) {
                continue;
            }
            const optional<crl_scope> scope = list.scope();
            if (scope.has_value() && scope->indirect_crl) {
                const vector<byte_vector>& crl_issuers = x509_cert_access::crl_issuer_directory_names(certificate);
                bool applicable = false;
                if (crl_issuers.empty()) {
                    applicable = list.issued_by(issuer);
                } else {
                    applicable = crl_issuer_matches(certificate, list);
                }
                const bool revoked_entry = list.is_revoked(certificate);
                if (!applicable && !revoked_entry) {
                    continue;
                }
                crl_matched = true;
                if (list.has_unknown_critical_extension()) {
                    note_crl_failure(x509_verify_error::invalid_chain, "CRL has an unhandled critical extension");
                    continue;
                }
                if (find_verified_signer(list) == nullptr) {
                    note_crl_failure(x509_verify_error::bad_signature, "indirect CRL signature could not be verified");
                    continue;
                }
                if (!list.is_time_valid(now)) {
                    note_crl_failure(x509_verify_error::expired, "CRL has expired");
                    continue;
                }
                if (revoked_entry) {
                    return make_result(x509_verify_error::revoked, "certificate has been revoked by indirect CRL");
                }
                if (!list.covers_all_revocation_reasons()) {
                    note_crl_failure(x509_verify_error::invalid_chain, "CRL only covers some revocation reasons");
                    continue;
                }
                crl_usable = true;
                continue;
            }
            if (!list.issued_by(issuer)) {
                continue;
            }
            crl_matched = true;
            if (list.has_unknown_critical_extension()) {
                note_crl_failure(x509_verify_error::invalid_chain, "CRL has an unhandled critical extension");
                continue;
            }
            if (find_verified_signer(list) == nullptr) {
                note_crl_failure(x509_verify_error::bad_signature, "CRL signature verification failed");
                continue;
            }
            if (!list.is_time_valid(now)) {
                note_crl_failure(x509_verify_error::expired, "CRL has expired");
                continue;
            }
            if (list.is_delta()) {
                deltas.push_back(&list);
            } else {
                bases.push_back(&list);
            }
        }

        if (!deltas.empty()) {
            optional<uint64_t> best_number;
            optional<bool> best_result;
            for (const crl* delta: deltas) {
                const optional<uint64_t> number = delta->crl_number();
                if (!number || (best_number && *number <= *best_number)) {
                    continue;
                }
                for (const crl* base: bases) {
                    const optional<bool> revoked = base->is_revoked_with_delta(certificate, *delta);
                    if (!revoked) {
                        continue;
                    }
                    best_number = number;
                    best_result = revoked;
                    break;
                }
            }
            if (best_result) {
                merged_result_known = true;
                if (*best_result) {
                    return make_result(x509_verify_error::revoked, "certificate has been revoked by CRL");
                }
                crl_usable = true;
            } else {
                // A delta CRL whose base is older than an available complete CRL no longer supersedes that complete CRL;
                // the complete CRL can still prove the status.
                bool all_superseded = true;
                for (const crl* delta: deltas) {
                    const optional<uint64_t> base_number = delta->base_crl_number();
                    bool superseded = false;
                    if (base_number) {
                        for (const crl* base: bases) {
                            const optional<uint64_t> number = base->crl_number();
                            if (number && *number > *base_number) {
                                superseded = true;
                                break;
                            }
                        }
                    }
                    if (!superseded) {
                        all_superseded = false;
                        break;
                    }
                }
                delta_unusable = !all_superseded;
            }
        }
        if (!crl_usable) {
            uint32_t covered_reasons = 0;
            for (const crl* base: bases) {
                if (base->is_revoked(certificate)) {
                    return make_result(x509_verify_error::revoked, "certificate has been revoked by CRL");
                }
                if (!base->covers_all_revocation_reasons()) {
                    note_crl_failure(x509_verify_error::invalid_chain, "CRL only covers some revocation reasons");
                    const optional<crl_scope> scope = base->scope();
                    if (scope) {
                        covered_reasons |= scope->reasons;
                    }
                    continue;
                }
                crl_usable = true;
            }
            if (!crl_usable && (covered_reasons & 0x1FFU) == 0x1FFU) {
                crl_usable = true;
            }
        }
        if (delta_unusable) {
            note_crl_failure(x509_verify_error::invalid_chain, "delta CRL has no matching base CRL");
        }
        if (ocsp_good) {
            return make_result(x509_verify_error::ok, "ok");
        }
        if (crl_usable) {
            if (strict && delta_unusable) {
                return make_result(crl_failure, crl_failure_message);
            }
            return make_result(x509_verify_error::ok, "ok");
        }
        if (!strict) {
            return make_result(x509_verify_error::ok, "ok");
        }
        if (ocsp_matched && ocsp_failure != x509_verify_error::ok) {
            return make_result(ocsp_failure, ocsp_failure_message);
        }
        if (crl_matched && crl_failure != x509_verify_error::ok) {
            return make_result(crl_failure, crl_failure_message);
        }
        if (require_proof) {
            return make_result(x509_verify_error::invalid_chain, "revocation proof is missing");
        }
        return make_result(x509_verify_error::ok, "ok");
    }

    bool load_crl_into(x509_store& store, path path_value) {
        file input;
        if (!input.open(move(path_value), false, file_access::read)) {
            return false;
        }
        const string content = input.read_binary();
        if (content.empty()) {
            return false;
        }
        size_t loaded = 0;
        const string_view text(content.view());
        if (text.contains("-----BEGIN ")) {
            string_view cursor = text;
            while (!cursor.empty()) {
                const size_t previous = cursor.size();
                const optional<pem_block> block = pem_decode_next(cursor);
                if (block) {
                    if (block->label == "X509 CRL" || block->label == "CRL") {
                        const optional<crl> list = crl::parse(const_byte_view(block->der.data(), block->der.size()));
                        if (list) {
                            store.add_crl(*list);
                            ++loaded;
                        }
                    }
                    continue;
                }
                // A malformed block must not hide later CRLs; if the cursor made no progress, stop.
                if (cursor.size() >= previous) {
                    break;
                }
            }
        } else {
            const optional<crl> list =
                    crl::parse(const_byte_view(reinterpret_cast<const byte_t*>(content.data()), content.size()));
            if (list) {
                store.add_crl(*list);
                ++loaded;
            }
        }
        return loaded != 0;
    }

    bool load_ocsp_response_into(x509_store& store, path path_value) {
        file input;
        if (!input.open(move(path_value), false, file_access::read)) {
            return false;
        }
        const string content = input.read_binary();
        if (content.empty()) {
            return false;
        }
        size_t loaded = 0;
        const string_view text(content.view());
        if (text.contains("-----BEGIN ")) {
            string_view cursor = text;
            while (!cursor.empty()) {
                const size_t previous = cursor.size();
                const optional<pem_block> block = pem_decode_next(cursor);
                if (block) {
                    if (block->label == "OCSP RESPONSE") {
                        const optional<ocsp_response> response =
                                ocsp_response::parse(const_byte_view(block->der.data(), block->der.size()));
                        if (response) {
                            store.add_ocsp_response(*response);
                            ++loaded;
                        }
                    }
                    continue;
                }
                if (cursor.size() >= previous) {
                    break;
                }
            }
        } else {
            const optional<ocsp_response> response = ocsp_response::parse(
                    const_byte_view(reinterpret_cast<const byte_t*>(content.data()), content.size()));
            if (response) {
                store.add_ocsp_response(*response);
                ++loaded;
            }
        }
        return loaded != 0;
    }
} // namespace


x509_store::x509_store() = default;

void x509_store::add_certificate(x509_cert certificate) {
    if (certificate.is_valid()) {
        certificates_.push_back(move(certificate));
    }
}

size_t x509_store::size() const noexcept { return certificates_.size(); }

void x509_store::add_distrusted_certificate(const x509_cert& certificate) {
    if (!certificate.is_valid()) {
        return;
    }
    for (const x509_cert& existing: distrusted_) {
        if (inner::same_der(existing, certificate)) {
            return;
        }
    }
    distrusted_.push_back(certificate);
}

void x509_store::clear_distrusted_certificates() noexcept { distrusted_.clear(); }

size_t x509_store::distrusted_count() const noexcept { return distrusted_.size(); }

bool x509_store::is_distrusted(const x509_cert& certificate) const {
    if (!certificate.is_valid()) {
        return false;
    }
    for (const x509_cert& distrusted: distrusted_) {
        if (inner::same_der(distrusted, certificate)) {
            return true;
        }
    }
    return false;
}

void x509_store::add_crl(crl value) {
    if (value.is_valid()) {
        crls_.push_back(move(value));
    }
}

bool x509_store::load_crl_file(path path_value) { return load_crl_into(*this, move(path_value)); }

void x509_store::add_ocsp_response(ocsp_response value) {
    if (value.is_valid()) {
        ocsp_responses_.push_back(move(value));
    }
}

bool x509_store::load_ocsp_response_file(path path_value) { return load_ocsp_response_into(*this, move(path_value)); }

void x509_store::set_revocation_mode(const x509_revocation_mode mode) noexcept { revocation_mode_ = mode; }

x509_revocation_mode x509_store::revocation_mode() const noexcept { return revocation_mode_; }

size_t x509_store::crl_count() const noexcept { return crls_.size(); }

size_t x509_store::ocsp_response_count() const noexcept { return ocsp_responses_.size(); }

void x509_store::add_ocsp_responder_certificate(x509_cert certificate) {
    if (certificate.is_valid()) {
        ocsp_responders_.push_back(move(certificate));
    }
}

size_t x509_store::ocsp_responder_count() const noexcept { return ocsp_responders_.size(); }

x509_verify_result x509_store::verify_ocsp_response_signature(const ocsp_response& response,
                                                              const x509_cert& issuer) const {
    if (!response.is_valid()) {
        return make_result(x509_verify_error::invalid_chain, "invalid OCSP response");
    }
    if (response.verify_signature(issuer)) {
        return make_result(x509_verify_error::ok, "ok");
    }
    vector<x509_cert> trusted;
    trusted.reserve(certificates_.size() + ocsp_responders_.size());
    for (const x509_cert& certificate: certificates_) {
        trusted.push_back(certificate);
    }
    for (const x509_cert& certificate: ocsp_responders_) {
        trusted.push_back(certificate);
    }
    if (!trusted.empty() && response.verify_signature(issuer, trusted)) {
        return make_result(x509_verify_error::ok, "ok");
    }
    return make_result(x509_verify_error::bad_signature,
                       "OCSP response signature could not be verified with the configured trust store");
}

optional<x509_cert> x509_store::find_issuer(const x509_cert& certificate) const {
    if (!certificate.is_valid()) {
        return none;
    }
    const x509_name issuer_name = certificate.issuer();
    for (const x509_cert& candidate: certificates_) {
        if (!candidate.is_valid() || !candidate.subject().equals(issuer_name)) {
            continue;
        }
        if (candidate.is_ca() && candidate.has_key_usage() && !candidate.key_cert_sign()) {
            continue;
        }
        if (certificate.verify_signature(candidate)) {
            return candidate;
        }
    }
    return none;
}

bool x509_store::load_file(path path_value) { return load_file_into(*this, move(path_value), nullptr); }

bool x509_store::load_directory(path path_value) {
    path_tree::scan_options options;
    options.files_only = true;
    const path_tree tree = path_tree::scan(path_value, options);
    size_t loaded = 0;
    for (const path& candidate: tree.all_file_paths()) {
        const string lower = candidate.str().lowercase();
        if (lower.ends_with(".pem") || lower.ends_with(".crt") || lower.ends_with(".cer")) {
            if (load_file(candidate)) {
                ++loaded;
            }
        }
    }
    return loaded != 0;
}

bool x509_store::load_default_paths(x509_load_statistics* statistics) {
    x509_load_statistics local;
    x509_load_statistics& stats = statistics != nullptr ? *statistics : local;
    stats = x509_load_statistics();
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HCERTSTORE store = ::CertOpenSystemStoreW(0, L"ROOT");
    if (store == nullptr) {
        ++stats.store_errors;
        stats.complete = false;
        return false;
    }
    ::SetLastError(ERROR_SUCCESS);
    ::PCCERT_CONTEXT context = nullptr;
    while ((context = ::CertEnumCertificatesInStore(store, context)) != nullptr) {
        ++stats.certificates_seen;
        const optional<x509_cert> certificate =
                x509_cert::parse(const_byte_view(context->pbCertEncoded, context->cbCertEncoded));
        if (certificate) {
            add_certificate(*certificate);
            ++stats.loaded;
        } else {
            ++stats.parse_failures;
        }
    }
    const ::DWORD enumeration_error = ::GetLastError();
    if (enumeration_error != ERROR_SUCCESS && enumeration_error != static_cast<::DWORD>(CRYPT_E_NOT_FOUND)) {
        ++stats.enumeration_errors;
        stats.complete = false;
    }
    if (::CertCloseStore(store, 0) == FALSE) {
        ++stats.store_errors;
        stats.complete = false;
    }
#else
    static const path bundle_paths[] = {path{"/etc/ssl/certs/ca-certificates.crt"},
                                        path{"/etc/pki/tls/certs/ca-bundle.crt"}, path{"/etc/ssl/cert.pem"},
                                        path{"/usr/local/share/certs/ca-root-nss.crt"}};
    for (const path& candidate: bundle_paths) {
        if (load_file_into(*this, candidate, &stats)) {
            break;
        }
    }
#endif
    return stats.loaded != 0;
}

x509_verify_result x509_store::verify(const vector<x509_cert>& chain, const string_view hostname,
                                      const size_t max_depth, const x509_purpose purpose) const {
    return verify_at(chain, hostname, system_clock::now(), max_depth, purpose);
}

x509_verify_result x509_store::verify_at(const vector<x509_cert>& chain, const string_view hostname,
                                         const system_clock::time_point now, const size_t max_depth,
                                         const x509_purpose purpose) const {
    if (chain.empty() || !chain[0].is_valid()) {
        return make_result(x509_verify_error::invalid_chain, "certificate chain is empty");
    }
    if (is_distrusted(chain[0])) {
        return make_result(x509_verify_error::distrusted, "certificate is distrusted");
    }
    for (const x509_cert& certificate: chain) {
        if (certificate.is_valid() && certificate.serial_number() == "00" && !is_trusted(certificates_, certificate)) {
            return make_result(x509_verify_error::invalid_chain,
                               "zero serial number is only allowed for trust anchors");
        }
    }
    vector<const x509_cert*> path;
    path.push_back(chain.data());
    const x509_cert* current = chain.data();
    auto usable_issuer = [&](const x509_cert& candidate) {
        if (is_trusted(certificates_, candidate)) {
            return true;
        }
        if (!candidate.is_ca()) {
            return false;
        }
        return !candidate.has_key_usage() || candidate.key_cert_sign();
    };
    while (!is_trusted(certificates_, *current)) {
        const x509_name issuer_name = current->issuer();
        vector<const x509_cert*> candidates;
        for (const x509_cert& untrusted: chain) {
            bool visited = false;
            for (const x509_cert* selected: path) {
                if (selected == &untrusted) {
                    visited = true;
                    break;
                }
            }
            if (!visited && untrusted.is_valid() && untrusted.subject().equals(issuer_name)) {
                candidates.push_back(&untrusted);
            }
        }
        // A subject may map to several trust anchors (for example after a key rollover that kept the name).
        // Try every candidate until one verifies, otherwise a stale anchor would shadow
        // the correct one when the certificate carries no Authority Key Identifier.
        for (const x509_cert& trusted: certificates_) {
            if (!trusted.subject().equals(issuer_name)) {
                continue;
            }
            bool known = false;
            for (const x509_cert* candidate: candidates) {
                if (candidate == &trusted) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                candidates.push_back(&trusted);
            }
        }
        if (candidates.empty()) {
            return make_result(x509_verify_error::untrusted_root, "no trusted issuer found");
        }
        const x509_cert* issuer = nullptr;
        const x509_cert* unusable_issuer = nullptr;
        for (const x509_cert* candidate: candidates) {
            bool visited = false;
            for (const x509_cert* selected: path) {
                if (selected == candidate) {
                    visited = true;
                    break;
                }
            }
            if (visited || !current->verify_signature(*candidate)) {
                continue;
            }
            if (!usable_issuer(*candidate)) {
                // Keep it as a fallback so the chain-extension checks below can report the precise reason
                // (not a CA, keyUsage, pathLenConstraint) instead of a generic signature failure.
                if (unusable_issuer == nullptr) {
                    unusable_issuer = candidate;
                }
                continue;
            }
            issuer = candidate;
            break;
        }
        if (issuer == nullptr) {
            issuer = unusable_issuer;
        }
        if (issuer == nullptr) {
            return make_result(x509_verify_error::bad_signature, "certificate signature verification failed");
        }
        if (is_distrusted(*issuer)) {
            return make_result(x509_verify_error::distrusted, "certificate is distrusted");
        }
        path.push_back(issuer);
        current = issuer;
        if (path.size() > max_depth + 2) {
            return make_result(x509_verify_error::invalid_chain, "certificate chain is too long");
        }
    }
    const size_t intermediate_count = path.size() >= 2 ? path.size() - 2 : 0;
    if (intermediate_count > max_depth) {
        return make_result(x509_verify_error::invalid_chain, "certificate chain is too long");
    }
    for (size_t depth = 0; depth < path.size(); ++depth) {
        const x509_cert& certificate = *path[depth];
        if (is_distrusted(certificate)) {
            return make_result(x509_verify_error::distrusted, "certificate chain contains a distrusted certificate");
        }
        if (now < certificate.not_before()) {
            return make_result(x509_verify_error::not_yet_valid, "certificate is not valid yet");
        }
        if (now > certificate.not_after()) {
            return make_result(x509_verify_error::expired, "certificate has expired");
        }
        if (certificate.has_unknown_critical_extension()) {
            return make_result(x509_verify_error::invalid_chain, "certificate has an unhandled critical extension");
        }
        if (purpose != x509_purpose::any && certificate.has_extended_key_usage() &&
            !certificate.permits_purpose(purpose)) {
            return make_result(x509_verify_error::invalid_chain,
                               "certificate extended key usage does not permit the requested purpose");
        }
    }
    for (size_t depth = 1; depth < path.size(); ++depth) {
        const x509_cert& issuer = *path[depth];
        size_t intermediate_count_below = 0;
        for (size_t index = 1; index < depth; ++index) {
            if (!path[index]->subject().equals(path[index]->issuer())) {
                ++intermediate_count_below;
            }
        }
        if (issuer.has_path_len_constraint() && issuer.path_len_constraint() < intermediate_count_below) {
            return make_result(x509_verify_error::invalid_chain, "path length constraint exceeded");
        }
        if (issuer.has_name_constraints()) {
            for (size_t subordinate = 0; subordinate < depth; ++subordinate) {
                if (subordinate != 0 && path[subordinate]->subject().equals(path[subordinate]->issuer())) {
                    continue;
                }
                if (!issuer.permits_certificate(*path[subordinate])) {
                    return make_result(x509_verify_error::invalid_chain, "certificate violates name constraints");
                }
            }
        }
        const bool anchor = depth + 1 == path.size();
        if (!anchor) {
            if (!issuer.is_ca()) {
                return make_result(x509_verify_error::missing_basic_constraints, "issuer is not a CA certificate");
            }
            if (issuer.has_key_usage() && !issuer.key_cert_sign()) {
                return make_result(x509_verify_error::invalid_chain,
                                   "issuer key usage does not permit certificate signing");
            }
        }
    }

    auto is_revoked_by_loaded_crl = [&](const x509_cert& candidate) -> bool {
        for (const x509_cert* issuer: path) {
            if (!issuer->subject().equals(candidate.issuer())) {
                continue;
            }
            for (const crl& list: crls_) {
                if (!list.applies_to(candidate) || !list.issued_by(*issuer) || !list.verify_signature(*issuer) ||
                    !list.is_time_valid(now) || list.has_unknown_critical_extension()) {
                    continue;
                }
                if (list.is_revoked(candidate)) {
                    return true;
                }
            }
        }
        for (const x509_cert& issuer: certificates_) {
            if (!issuer.subject().equals(candidate.issuer())) {
                continue;
            }
            for (const crl& list: crls_) {
                if (!list.applies_to(candidate) || !list.issued_by(issuer) || !list.verify_signature(issuer) ||
                    !list.is_time_valid(now) || list.has_unknown_critical_extension()) {
                    continue;
                }
                if (list.is_revoked(candidate)) {
                    return true;
                }
            }
        }
        return false;
    };

    auto is_crl_signer_candidate = [&](const x509_cert& candidate) -> bool {
        if (!candidate.is_valid() || is_distrusted(candidate) || now < candidate.not_before() ||
            now > candidate.not_after()) {
            return false;
        }
        if (is_revoked_by_loaded_crl(candidate)) {
            return false;
        }
        if (candidate.has_key_usage() && !x509_cert_access::key_usage_crl_sign(candidate)) {
            return false;
        }
        if (is_trusted(certificates_, candidate)) {
            return true;
        }
        for (const x509_cert* issuer: path) {
            if (issuer->subject().equals(candidate.issuer()) && candidate.verify_signature(*issuer)) {
                return true;
            }
        }
        for (const x509_cert& issuer: certificates_) {
            if (issuer.subject().equals(candidate.issuer()) && candidate.verify_signature(issuer)) {
                return true;
            }
        }
        return false;
    };

    vector<x509_cert> revocation_signers;
    revocation_signers.reserve(path.size() + certificates_.size() + ocsp_responders_.size());
    for (const x509_cert* certificate: path) {
        revocation_signers.push_back(*certificate);
    }
    for (const x509_cert& certificate: certificates_) {
        revocation_signers.push_back(certificate);
    }
    for (const x509_cert& certificate: ocsp_responders_) {
        revocation_signers.push_back(certificate);
    }
    for (const x509_cert& certificate: chain) {
        if (is_crl_signer_candidate(certificate)) {
            revocation_signers.push_back(certificate);
        }
    }
    for (size_t depth = 0; depth + 1 < path.size(); ++depth) {
        const x509_verify_result revocation = evaluate_revocation(
                crls_, ocsp_responses_, revocation_signers, revocation_signers, revocation_mode_,
                revocation_mode_ == x509_revocation_mode::require && depth == 0, *path[depth], *path[depth + 1], now);
        if (!revocation) {
            return revocation;
        }
    }
    return check_hostname(chain[0], hostname);
}

NEFORCE_END_NAMESPACE__
