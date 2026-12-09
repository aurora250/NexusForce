#ifndef NEFORCE_TESTS_CRYPTO_HELPER_HPP__
#define NEFORCE_TESTS_CRYPTO_HELPER_HPP__
#include <NeForce/core/hash/sha256.hpp>
namespace test {
    using namespace neforce;

    inline byte_vector digest_of(const string_view text) {
        return SHA256::hash(const_byte_view(reinterpret_cast<const byte_t*>(text.data()), text.size()));
    }
} // namespace test
#endif // NEFORCE_TESTS_CRYPTO_HELPER_HPP__
