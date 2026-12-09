#ifndef NEFORCE_TESTS_BYTES_HELPER_HPP__
#define NEFORCE_TESTS_BYTES_HELPER_HPP__
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/string/string_view.hpp>
namespace test {
    using namespace neforce;

    inline byte_vector to_bytes(const string_view view) {
        return byte_vector(reinterpret_cast<const byte_t*>(view.data()),
                           reinterpret_cast<const byte_t*>(view.data()) + view.size());
    }

    inline byte_vector concat(const byte_vector& lhs, const byte_vector& rhs) {
        byte_vector result = lhs;
        result.insert(result.end(), rhs.begin(), rhs.end());
        return result;
    }

    inline bool same_bytes(const byte_vector& lhs, const byte_vector& rhs) { return lhs == rhs; }
} // namespace test
#endif // NEFORCE_TESTS_BYTES_HELPER_HPP__
