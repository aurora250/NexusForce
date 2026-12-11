#ifndef NEFORCE_TESTS_HELPER_BYTES_HPP__
#define NEFORCE_TESTS_HELPER_BYTES_HPP__
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/string/string.hpp>
namespace neforce::test {
    inline byte_vector text_bytes(const string_view text) {
        return byte_vector(reinterpret_cast<const byte_t*>(text.data()),
                           reinterpret_cast<const byte_t*>(text.data()) + text.size());
    }

} // namespace neforce::test
#endif // NEFORCE_TESTS_HELPER_BYTES_HPP__
