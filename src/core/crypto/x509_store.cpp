#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path_tree.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <wincrypt.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bool same_der(const x509_cert& lhs, const x509_cert& rhs) {
        const byte_vector a = lhs.der();
        const byte_vector b = rhs.der();
        if (a.size() != b.size()) {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i] != b[i]) {
                return false;
            }
        }
        return true;
    }

    char ascii_lower(const char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

    bool equals_ignore_case(const string_view lhs, const string_view rhs) {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        for (size_t i = 0; i < lhs.size(); ++i) {
            if (ascii_lower(lhs[i]) != ascii_lower(rhs[i])) {
                return false;
            }
        }
        return true;
    }

    bool is_ip_literal(const string_view value) {
        if (value.empty()) {
            return false;
        }
        bool has_colon = false;
        for (size_t i = 0; i < value.size(); ++i) {
            const char c = value[i];
            if (c == ':') {
                has_colon = true;
            } else if ((c < '0' || c > '9') && c != '.') {
                return false;
            }
        }
        return has_colon || value.find('.') != string_view::npos;
    }

    bool dns_matches(const string_view hostname, const string_view pattern) {
        if (pattern.size() >= 2 && pattern[0] == '*' && pattern[1] == '.') {
            const string_view suffix = pattern.substr(1);
            if (hostname.size() <= suffix.size()) {
                return false;
            }
            const string_view tail = hostname.substr(hostname.size() - suffix.size());
            if (!equals_ignore_case(tail, suffix)) {
                return false;
            }
            const string_view prefix = hostname.substr(0, hostname.size() - suffix.size());
            return !prefix.empty() && prefix.find('.') == string_view::npos;
        }
        return equals_ignore_case(hostname, pattern);
    }

    x509_verify_result make_result(const x509_verify_error error, const char* message) {
        x509_verify_result result;
        result.error = error;
        result.message = message;
        return result;
    }

    x509_verify_result check_hostname(const x509_cert& leaf, const string_view hostname) {
        if (hostname.empty()) {
            return make_result(x509_verify_error::ok, "ok");
        }
        const vector<string> dns = leaf.dns_names();
        const vector<string> ips = leaf.ip_addresses();
        if (is_ip_literal(hostname)) {
            for (const string& address: ips) {
                if (equals_ignore_case(address.view(), hostname)) {
                    return make_result(x509_verify_error::ok, "ok");
                }
            }
            return make_result(x509_verify_error::hostname_mismatch, "IP address is not present in subjectAltName");
        }
        for (const string& name: dns) {
            if (dns_matches(hostname, name.view())) {
                return make_result(x509_verify_error::ok, "ok");
            }
        }
        if (dns.empty()) {
            const string common_name = leaf.subject().common_name();
            if (!common_name.empty() && dns_matches(hostname, common_name.view())) {
                return make_result(x509_verify_error::ok, "ok");
            }
        }
        return make_result(x509_verify_error::hostname_mismatch, "certificate is not valid for the requested hostname");
    }

    bool is_trusted(const vector<x509_cert>& certificates, const x509_cert& certificate) {
        for (const x509_cert& trusted: certificates) {
            if (same_der(trusted, certificate)) {
                return true;
            }
        }
        return false;
    }

    const x509_cert* find_issuer(const vector<x509_cert>& certificates, const x509_cert& certificate) {
        const x509_name issuer = certificate.issuer();
        for (const x509_cert& candidate: certificates) {
            if (candidate.subject().equals(issuer)) {
                return &candidate;
            }
        }
        return nullptr;
    }
} // namespace


x509_store::x509_store() = default;

void x509_store::add_certificate(x509_cert certificate) {
    if (certificate.is_valid()) {
        certificates_.push_back(move(certificate));
    }
}

size_t x509_store::size() const noexcept { return certificates_.size(); }

bool x509_store::load_file(path path_value) {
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
    if (text.find("BEGIN") != string_view::npos) {
        string_view cursor = text;
        while (true) {
            const optional<pem_block> block = pem_decode_next(cursor);
            if (!block) {
                break;
            }
            if (block->label == "CERTIFICATE") {
                const optional<x509_cert> certificate =
                        x509_cert::parse(const_byte_view(block->der.data(), block->der.size()));
                if (certificate) {
                    add_certificate(*certificate);
                    ++loaded;
                }
            }
        }
    } else {
        const optional<x509_cert> certificate =
                x509_cert::parse(const_byte_view(reinterpret_cast<const byte_t*>(content.data()), content.size()));
        if (certificate) {
            add_certificate(*certificate);
            ++loaded;
        }
    }
    return loaded != 0;
}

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

bool x509_store::load_default_paths() {
    size_t loaded = 0;
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HCERTSTORE store = ::CertOpenSystemStoreW(0, L"ROOT");
    if (store != nullptr) {
        ::PCCERT_CONTEXT context = nullptr;
        while ((context = ::CertEnumCertificatesInStore(store, context)) != nullptr) {
            const optional<x509_cert> certificate =
                    x509_cert::parse(const_byte_view(context->pbCertEncoded, context->cbCertEncoded));
            if (certificate) {
                add_certificate(*certificate);
                ++loaded;
            }
        }
        ::CertCloseStore(store, 0);
    }
#else
    static const path bundle_paths[] = {path{"/etc/ssl/certs/ca-certificates.crt"},
                                        path{"/etc/pki/tls/certs/ca-bundle.crt"}, path{"/etc/ssl/cert.pem"},
                                        path{"/usr/local/share/certs/ca-root-nss.crt"}};
    for (const path& candidate: bundle_paths) {
        if (load_file(candidate)) {
            ++loaded;
            break;
        }
    }
#endif
    return loaded != 0;
}

x509_verify_result x509_store::verify(const vector<x509_cert>& chain, const string_view hostname) const {
    if (chain.empty() || !chain[0].is_valid()) {
        return make_result(x509_verify_error::invalid_chain, "certificate chain is empty");
    }
    const system_clock::time_point now = system_clock::now();
    const x509_cert* current = chain.data();
    for (size_t depth = 0; depth <= 8; ++depth) {
        if (now < current->not_before()) {
            return make_result(x509_verify_error::not_yet_valid, "certificate is not valid yet");
        }
        if (now > current->not_after()) {
            return make_result(x509_verify_error::expired, "certificate has expired");
        }
        if (is_trusted(certificates_, *current)) {
            return check_hostname(chain[0], hostname);
        }
        const x509_cert* issuer = nullptr;
        if (depth + 1 < chain.size() && chain[depth + 1].subject().equals(current->issuer())) {
            issuer = &chain[depth + 1];
        } else {
            issuer = find_issuer(certificates_, *current);
        }
        if (issuer == nullptr) {
            return make_result(x509_verify_error::untrusted_root, "no trusted issuer found");
        }
        if (!current->verify_signature(*issuer)) {
            return make_result(x509_verify_error::bad_signature, "certificate signature verification failed");
        }
        if (!is_trusted(certificates_, *issuer) && !issuer->is_ca()) {
            return make_result(x509_verify_error::missing_basic_constraints, "issuer is not a CA certificate");
        }
        current = issuer;
    }
    return make_result(x509_verify_error::invalid_chain, "certificate chain is too long");
}

NEFORCE_END_NAMESPACE__
