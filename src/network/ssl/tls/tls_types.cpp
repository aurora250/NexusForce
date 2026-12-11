#include <NeForce/network/ssl/tls/tls_types.hpp>
NEFORCE_BEGIN_NAMESPACE__

tls_cipher_traits cipher_traits(const tls_cipher_suite suite) noexcept {
    switch (suite) {
        case tls_cipher_suite::tls_aes_128_gcm_sha256:
            return {tls_version::tls_1_3, true, 16, 12, 16};
        case tls_cipher_suite::tls_aes_256_gcm_sha384:
            return {tls_version::tls_1_3, true, 32, 12, 16};
        case tls_cipher_suite::tls_chacha20_poly1305_sha256:
            return {tls_version::tls_1_3, true, 32, 12, 16};
        case tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256:
        case tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256:
            return {tls_version::tls_1_2, true, 16, 12, 16};
        case tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384:
        case tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384:
            return {tls_version::tls_1_2, true, 32, 12, 16};
        case tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256:
        case tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256:
            return {tls_version::tls_1_2, true, 32, 12, 16};
        default:
            return {};
    }
}

string_view cipher_suite_name(const tls_cipher_suite suite) noexcept {
    switch (suite) {
        case tls_cipher_suite::tls_aes_128_gcm_sha256:
            return "TLS_AES_128_GCM_SHA256";
        case tls_cipher_suite::tls_aes_256_gcm_sha384:
            return "TLS_AES_256_GCM_SHA384";
        case tls_cipher_suite::tls_chacha20_poly1305_sha256:
            return "TLS_CHACHA20_POLY1305_SHA256";
        case tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256:
            return "TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256";
        case tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384:
            return "TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384";
        case tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256:
            return "TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256";
        case tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384:
            return "TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384";
        case tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256:
            return "TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256";
        case tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256:
            return "TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256";
        default:
            return "UNKNOWN";
    }
}

optional<tls_cipher_suite> cipher_suite_from_name(const string_view name) {
    string lowered(name.trim());
    lowered.lowercase();
    constexpr tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                           tls_cipher_suite::tls_aes_256_gcm_sha384,
                                           tls_cipher_suite::tls_chacha20_poly1305_sha256,
                                           tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256,
                                           tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384,
                                           tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                           tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384,
                                           tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256,
                                           tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256};
    for (const tls_cipher_suite suite: suites) {
        const string_view expected = cipher_suite_name(suite);
        if (lowered.size() != expected.size()) {
            continue;
        }
        bool equal = true;
        for (size_t index = 0; index < expected.size(); ++index) {
            char chr = expected[index];
            if (chr >= 'A' && chr <= 'Z') {
                chr = static_cast<char>(chr - 'A' + 'a');
            }
            if (lowered[index] != chr) {
                equal = false;
                break;
            }
        }
        if (equal) {
            return suite;
        }
    }
    return none;
}

string_view tls_version_name(const tls_version version) noexcept {
    switch (version) {
        case tls_version::tls_1_2:
            return "TLSv1.2";
        case tls_version::tls_1_3:
            return "TLSv1.3";
        default:
            return "UNKNOWN";
    }
}

NEFORCE_END_NAMESPACE__
