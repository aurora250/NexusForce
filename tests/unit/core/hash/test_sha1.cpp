#include <NeForce/core/hash/sha1.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SHA1Test, HashHexEmptyString) {
    EXPECT_EQ(SHA1::hash_hex(const_byte_view{}), string("da39a3ee5e6b4b0d3255bfef95601890afd80709"));
}

TEST(SHA1Test, HashHexAbc) {
    const byte_t data[] = {'a', 'b', 'c'};
    EXPECT_EQ(SHA1::hash_hex(const_byte_view{data, 3}), string("a9993e364706816aba3e25717850c26c9cd0d89d"));
}

TEST(SHA1Test, HashReturnSize) { EXPECT_EQ(SHA1::hash(const_byte_view{}).size(), static_cast<size_t>(20)); }

TEST(SHA1Test, ConvenienceFunctionReturnsRawBytes) {
    const string raw = sha1(string_view{"abc"});
    const byte_vector expected{0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e,
                               0x25, 0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
    ASSERT_EQ(raw.size(), expected.size());
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(static_cast<byte_t>(raw[i]), expected[i]);
    }
}
