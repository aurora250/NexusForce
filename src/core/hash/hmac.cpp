#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/hash/md5.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    using digest_function = byte_vector (*)(const_byte_view);

    struct hmac_traits {
        digest_function digest;
        size_t block_size;
    };

    // RFC 2104 block sizes: MD5/SHA-1/SHA-256 use 64 bytes, SHA-384/SHA-512 use 128 bytes.
    hmac_traits traits_for(const hmac_algorithm algorithm) noexcept {
        switch (algorithm) {
            case hmac_algorithm::md5:
                return {MD5::hash, 64};
            case hmac_algorithm::sha1:
                return {SHA1::hash, 64};
            case hmac_algorithm::sha384:
                return {SHA384::hash, 128};
            case hmac_algorithm::sha512:
                return {SHA512::hash, 128};
            case hmac_algorithm::sha256:
            default:
                return {SHA256::hash, 64};
        }
    }
} // namespace


byte_vector HMAC::hash(const hmac_algorithm algorithm, const_byte_view key, const_byte_view data) {
    const hmac_traits traits = traits_for(algorithm);
    byte_vector normalized(key);
    if (normalized.size() > traits.block_size) {
        normalized = traits.digest(normalized.view());
    }
    normalized.resize(traits.block_size, 0);

    byte_vector inner(traits.block_size + data.size());
    for (size_t index = 0; index < traits.block_size; ++index) {
        inner[index] = static_cast<byte_t>(normalized[index] ^ 0x36U);
    }
    if (!data.empty()) {
        memory_copy(inner.data() + traits.block_size, data.data(), data.size());
    }
    const byte_vector inner_digest = traits.digest(inner.view());

    byte_vector outer(traits.block_size + inner_digest.size());
    for (size_t index = 0; index < traits.block_size; ++index) {
        outer[index] = static_cast<byte_t>(normalized[index] ^ 0x5CU);
    }
    memory_copy(outer.data() + traits.block_size, inner_digest.data(), inner_digest.size());
    return traits.digest(outer.view());
}

NEFORCE_END_NAMESPACE__
