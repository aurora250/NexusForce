#ifndef NEFORCE_TESTS_HELPER_TLS_RECORDS_HPP__
#define NEFORCE_TESTS_HELPER_TLS_RECORDS_HPP__
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include <gtest/gtest.h>
#include "tls_vectors.hpp"
namespace neforce::test {
    template <typename Keys>
    Keys keys_of(const vector_case& item) {
        Keys keys;
        keys.suite = static_cast<tls_cipher_suite>(item.number("suite"));
        keys.key = item.bytes("key");
        keys.iv = item.bytes("iv");
        return keys;
    }

    template <typename Layer>
    void advance_sequence(Layer& layer, const uint64_t count) {
        for (uint64_t index = 0; index < count; ++index) {
            const byte_vector discarded = layer.seal(tls_content_type::application_data, const_byte_view());
            (void) discarded;
        }
    }

    inline void expect_record_matches(const vector_case& item, const byte_vector& actual) {
        if (item.has("record")) {
            EXPECT_EQ(to_hex(actual), item.raw("record")) << item.name.data();
            return;
        }
        ASSERT_TRUE(item.has("record_sha256")) << item.name.data();
        EXPECT_EQ(actual.size(), static_cast<size_t>(item.number("record_length"))) << item.name.data();
        EXPECT_EQ(to_hex(SHA256::hash(actual.view())), item.raw("record_sha256")) << item.name.data();
    }
} // namespace neforce::test
#endif // NEFORCE_TESTS_HELPER_TLS_RECORDS_HPP__
