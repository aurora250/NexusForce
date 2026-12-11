#include <NeForce/core/container/map.hpp>
#include <NeForce/core/hash/blake2.hpp>
#include <NeForce/core/hash/blake3.hpp>
#include <NeForce/core/hash/md5.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/hash/shake256.hpp>
#include <helper/vector_fixture.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    size_t requested_length(const json_value& c, const char* key) {
        const json_value* value = test::optional_member(c, key);
        return value == nullptr ? 0 : static_cast<size_t>(test::as_u64(*value));
    }

    byte_vector digest_for(const string& algo, const byte_vector& input, const json_value& c) {
        const const_byte_view data = input.view();
        if (algo == "sha1") {
            return SHA1::hash(data);
        }
        if (algo == "sha256") {
            return SHA256::hash(data);
        }
        if (algo == "sha384") {
            return SHA384::hash(data);
        }
        if (algo == "sha512") {
            return SHA512::hash(data);
        }
        if (algo == "md5") {
            return MD5::hash(data);
        }
        if (algo == "blake2b") {
            const size_t digest_size =
                    test::optional_member(c, "digest_size") == nullptr ? 64 : requested_length(c, "digest_size");
            const json_value* key = test::optional_member(c, "key");
            if (key != nullptr) {
                const byte_vector decoded = test::bytes_of(*key);
                return BLAKE2b::keyed_hash(data, decoded.view(), digest_size);
            }
            return BLAKE2b::hash(data, digest_size);
        }
        if (algo == "blake2s") {
            const size_t digest_size =
                    test::optional_member(c, "digest_size") == nullptr ? 32 : requested_length(c, "digest_size");
            const json_value* key = test::optional_member(c, "key");
            if (key != nullptr) {
                const byte_vector decoded = test::bytes_of(*key);
                return BLAKE2s::keyed_hash(data, decoded.view(), digest_size);
            }
            return BLAKE2s::hash(data, digest_size);
        }
        if (algo == "blake3") {
            return BLAKE3::hash(data);
        }
        if (algo == "blake3_xof") {
            return BLAKE3::hash_xof(data, requested_length(c, "out_len"));
        }
        if (algo == "blake3_keyed") {
            const byte_vector key = test::bytes_of(test::member_or_throw(c, "key"));
            return BLAKE3::keyed_hash(key.view(), data);
        }
        if (algo == "blake3_derive") {
            const byte_vector context = test::bytes_of(test::member_or_throw(c, "context"));
            const size_t length = test::optional_member(c, "out_len") == nullptr ? 32 : requested_length(c, "out_len");
            return BLAKE3::derive_key(context.view(), data, length);
        }
        if (algo == "shake256") {
            return SHAKE256::hash(data, requested_length(c, "out_len"));
        }
        throw value_exception(("unknown algorithm: " + algo).data());
    }
} // namespace


TEST(HashDifferential, ReferenceVectors) {
    const test::fixture vectors("hash/hash_differential.json");
    const json_value& root = vectors.root();
    const json_value& inputs = test::member_or_throw(root, "inputs");
    const json_value& cases = test::member_or_throw(root, "cases");
    ASSERT_TRUE(cases.is_array());
    ASSERT_GT(cases.as_array().size(), 300U);

    map<string, byte_vector> cache;
    size_t checked = 0;
    for (const json_value& c: cases.as_array()) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const string algo = test::as_text(test::member_or_throw(c, "algo"));
        const string input_id = test::as_text(test::member_or_throw(c, "in"));
        auto cached = cache.find(input_id);
        if (cached == cache.end()) {
            const json_value* input = inputs.as_object().get_member(string_view(input_id.data(), input_id.size()));
            ASSERT_NE(input, nullptr) << input_id.data();
            cached = cache.emplace(input_id, test::resolve_input(*input)).first;
        }
        const byte_vector actual = digest_for(algo, cached->second, c);
        test::expect_hex(actual, test::as_text(test::member_or_throw(c, "out")), id);
        ++checked;
    }
    EXPECT_EQ(checked, cases.as_array().size());
}

TEST(HashDifferential, OutputLengths) {
    const byte_vector data = test::pattern_bytes(0x1234, 200);
    EXPECT_EQ(SHA1::hash(data.view()).size(), 20U);
    EXPECT_EQ(MD5::hash(data.view()).size(), 16U);
    EXPECT_EQ(SHA256::hash(data.view()).size(), 32U);
    EXPECT_EQ(SHA384::hash(data.view()).size(), 48U);
    EXPECT_EQ(SHA512::hash(data.view()).size(), 64U);
    EXPECT_EQ(BLAKE3::hash(data.view()).size(), 32U);
    for (size_t size = 1; size <= 64; ++size) {
        EXPECT_EQ(BLAKE2b::hash(data.view(), size).size(), size);
    }
    for (size_t size = 1; size <= 32; ++size) {
        EXPECT_EQ(BLAKE2s::hash(data.view(), size).size(), size);
    }
    for (const size_t size: {0U, 1U, 31U, 32U, 33U, 136U, 137U, 1024U}) {
        EXPECT_EQ(SHAKE256::hash(data.view(), size).size(), size);
        EXPECT_EQ(BLAKE3::hash_xof(data.view(), size).size(), size);
    }
}

TEST(HashDifferential, XofIsPrefixStable) {
    const byte_vector data = test::pattern_bytes(0x5678, 777);
    const byte_vector shake_long = SHAKE256::hash(data.view(), 512);
    for (const size_t size: {0U, 1U, 32U, 64U, 136U, 137U, 255U, 511U}) {
        const byte_vector short_output = SHAKE256::hash(data.view(), size);
        ASSERT_EQ(short_output.size(), size);
        for (size_t i = 0; i < size; ++i) {
            ASSERT_EQ(short_output[i], shake_long[i]) << "shake256 prefix differs at " << i;
        }
    }
    const byte_vector blake3_long = BLAKE3::hash_xof(data.view(), 1024);
    const byte_vector blake3_hash = BLAKE3::hash(data.view());
    for (size_t i = 0; i < blake3_hash.size(); ++i) {
        ASSERT_EQ(blake3_hash[i], blake3_long[i]) << "blake3 xof prefix differs at " << i;
    }
}

TEST(HashDifferential, InvalidParametersThrow) {
    const byte_vector data = test::pattern_bytes(0x99, 16);
    EXPECT_THROW(BLAKE2b::hash(data.view(), 0), value_exception);
    EXPECT_THROW(BLAKE2b::hash(data.view(), 65), value_exception);
    EXPECT_THROW(BLAKE2s::hash(data.view(), 0), value_exception);
    EXPECT_THROW(BLAKE2s::hash(data.view(), 33), value_exception);
    const byte_vector short_key(16, 0);
    EXPECT_THROW(BLAKE3::keyed_hash(short_key.view(), data.view()), value_exception);
    const byte_vector long_key(33, 0);
    EXPECT_THROW(BLAKE3::keyed_hash(long_key.view(), data.view()), value_exception);
    EXPECT_THROW(BLAKE2b::keyed_hash(data.view(), byte_vector(65, 0).view(), 64), value_exception);
    EXPECT_THROW(BLAKE2s::keyed_hash(data.view(), byte_vector(33, 0).view(), 32), value_exception);
}

TEST(HashDifferential, HexMatchesBytes) {
    const byte_vector data = test::pattern_bytes(0xABCD, 300);
    EXPECT_EQ(SHA1::hash_hex(data.view()), to_hex(SHA1::hash(data.view())));
    EXPECT_EQ(SHA256::hash_hex(data.view()), to_hex(SHA256::hash(data.view())));
    EXPECT_EQ(SHA384::hash_hex(data.view()), to_hex(SHA384::hash(data.view())));
    EXPECT_EQ(SHA512::hash_hex(data.view()), to_hex(SHA512::hash(data.view())));
    EXPECT_EQ(MD5::hash_hex(data.view()), to_hex(MD5::hash(data.view())));
    EXPECT_EQ(BLAKE2b::hash_hex(data.view()), to_hex(BLAKE2b::hash(data.view())));
    EXPECT_EQ(BLAKE2s::hash_hex(data.view()), to_hex(BLAKE2s::hash(data.view())));
    EXPECT_EQ(BLAKE3::hash_hex(data.view()), to_hex(BLAKE3::hash(data.view())));
}

TEST(HashDifferential, SingleBitAvalanche) {
    const byte_vector baseline = test::pattern_bytes(0x44, 64);
    for (const size_t index: {0U, 7U, 31U, 63U}) {
        byte_vector flipped = baseline;
        flipped[index] ^= 0x01;
        EXPECT_NE(to_hex(SHA256::hash(baseline.view())), to_hex(SHA256::hash(flipped.view()))) << index;
        EXPECT_NE(to_hex(MD5::hash(baseline.view())), to_hex(MD5::hash(flipped.view()))) << index;
        EXPECT_NE(to_hex(SHA512::hash(baseline.view())), to_hex(SHA512::hash(flipped.view()))) << index;
        EXPECT_NE(to_hex(BLAKE3::hash(baseline.view())), to_hex(BLAKE3::hash(flipped.view()))) << index;
        EXPECT_NE(to_hex(BLAKE2b::hash(baseline.view())), to_hex(BLAKE2b::hash(flipped.view()))) << index;
    }
}
