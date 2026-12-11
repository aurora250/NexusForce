#ifndef NEFORCE_TESTS_HELPER_BYTES_HPP__
#define NEFORCE_TESTS_HELPER_BYTES_HPP__
#include <NeForce/core/string/string.hpp>
namespace neforce::test {
    template <typename T>
    byte_vector bytes(const std::initializer_list<T> values) {
        byte_vector out;
        out.reserve(values.size());
        for (const T value: values) {
            out.push_back(static_cast<byte_t>(value));
        }
        return out;
    }

    inline byte_vector text_bytes(const string_view text) {
        return byte_vector(reinterpret_cast<const byte_t*>(text.data()),
                           reinterpret_cast<const byte_t*>(text.data()) + text.size());
    }

    inline string text_of(const const_byte_view bytes) {
        return bytes.empty() ? string{} : string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
} // namespace neforce::test
#endif // NEFORCE_TESTS_HELPER_BYTES_HPP__
