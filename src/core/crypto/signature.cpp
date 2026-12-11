#include <NeForce/core/crypto/signature.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    struct signature_entry {
        signature_algorithm algorithm;
        digest_algorithm digest;
        bool requires_pss;
        bool is_ecdsa;
        bool is_eddsa;
        string_view name;
    };

    constexpr signature_entry signature_table[] = {
            {signature_algorithm::rsa_pkcs1_sha256, digest_algorithm::sha256, false, false, false, "rsa_pkcs1_sha256"},
            {signature_algorithm::rsa_pkcs1_sha384, digest_algorithm::sha384, false, false, false, "rsa_pkcs1_sha384"},
            {signature_algorithm::rsa_pkcs1_sha512, digest_algorithm::sha512, false, false, false, "rsa_pkcs1_sha512"},
            {signature_algorithm::ecdsa_secp256r1_sha256, digest_algorithm::sha256, false, true, false,
             "ecdsa_secp256r1_sha256"},
            {signature_algorithm::ecdsa_secp384r1_sha384, digest_algorithm::sha384, false, true, false,
             "ecdsa_secp384r1_sha384"},
            {signature_algorithm::ecdsa_secp521r1_sha512, digest_algorithm::sha512, false, true, false,
             "ecdsa_secp521r1_sha512"},
            {signature_algorithm::rsa_pss_rsae_sha256, digest_algorithm::sha256, true, false, false,
             "rsa_pss_rsae_sha256"},
            {signature_algorithm::rsa_pss_rsae_sha384, digest_algorithm::sha384, true, false, false,
             "rsa_pss_rsae_sha384"},
            {signature_algorithm::rsa_pss_rsae_sha512, digest_algorithm::sha512, true, false, false,
             "rsa_pss_rsae_sha512"},
            {signature_algorithm::ed25519, digest_algorithm::sha512, false, false, true, "ed25519"},
    };
} // namespace


signature_traits signature_algorithm_traits(const signature_algorithm algorithm) noexcept {
    for (const auto& entry: signature_table) {
        if (entry.algorithm == algorithm) {
            return {entry.digest, entry.requires_pss, entry.is_ecdsa, entry.is_eddsa};
        }
    }
    return {digest_algorithm::sha256, false, false, false};
}

string_view signature_algorithm_name(const signature_algorithm algorithm) noexcept {
    for (const auto& entry: signature_table) {
        if (entry.algorithm == algorithm) {
            return entry.name;
        }
    }
    return "unknown";
}

optional<signature_algorithm> signature_algorithm_from_name(const string_view name) {
    for (const auto& entry: signature_table) {
        if (name.compare_ignore_case(entry.name) == 0) {
            return entry.algorithm;
        }
    }
    return none;
}

NEFORCE_END_NAMESPACE__
