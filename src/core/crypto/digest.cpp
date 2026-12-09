#include <NeForce/core/crypto/digest.hpp>
NEFORCE_BEGIN_NAMESPACE__

size_t digest_size(const digest_algorithm algorithm) noexcept {
    switch (algorithm) {
        case digest_algorithm::sha256:
            return 32;
        case digest_algorithm::sha384:
            return 48;
        case digest_algorithm::sha512:
            return 64;
        case digest_algorithm::sha1:
            return 20;
        default:
            return 0;
    }
}

string_view digest_name(const digest_algorithm algorithm) noexcept {
    switch (algorithm) {
        case digest_algorithm::sha256:
            return "sha256";
        case digest_algorithm::sha384:
            return "sha384";
        case digest_algorithm::sha512:
            return "sha512";
        case digest_algorithm::sha1:
            return "sha1";
        default:
            return "unknown";
    }
}

NEFORCE_END_NAMESPACE__
