#include <NeForce/core/hash/sha512.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SHA512Test, HashHexEmptyString) {
    EXPECT_EQ(SHA512::hash_hex(const_byte_view{}), "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
                                                   "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e");
}

TEST(SHA512Test, HashHexAbc) {
    const byte_t data[] = {'a', 'b', 'c'};
    EXPECT_EQ(SHA512::hash_hex(const_byte_view{data, 3}),
              "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
              "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
}

TEST(SHA512Test, HashHexQuickBrownFox) {
    const string_view text{"The quick brown fox jumps over the lazy dog"};
    EXPECT_EQ(sha512(text), "07e547d9586f6a73f73fbac0435ed76951218fb7d0c8d788a309d785436bbb64"
                            "2e93a252a954f23912547d1e8a3b5ed6e1bfd7097821233fa0538f3db854fee6");
}

TEST(SHA512Test, HashReturnSize) {
    EXPECT_EQ(SHA512::hash(const_byte_view{}).size(), static_cast<size_t>(64));
    EXPECT_EQ(SHA512::hash_hex(const_byte_view{}).size(), static_cast<size_t>(128));
}

TEST(SHA512Test, HashDeterministic) {
    const byte_t data[] = {0x00, 0x11, 0x22, 0x33, 0x44};
    EXPECT_EQ(SHA512::hash(const_byte_view{data, 5}), SHA512::hash(const_byte_view{data, 5}));
}

TEST(SHA512Test, HashMultiBlock) {
    string input;
    for (size_t i = 0; i < 1000; ++i) {
        input.push_back('a');
    }
    EXPECT_EQ(sha512(input), "67ba5535a46e3f86dbfbed8cbbaf0125c76ed549ff8b0b9e03e0c88cf90fa634"
                             "fa7b12b47d77b694de488ace8d9a65967dc96df599727d3292a8d9d447709c97");
}

TEST(SHA512Test, HashPaddingBoundaries) {
    string input;
    for (size_t i = 0; i < 111; ++i) {
        input.push_back('x');
    }
    EXPECT_EQ(sha512(input), "9a2a120825c2319867758ec277924f6faa254968bf752046dacdd948d8ad299b"
                             "10359fd04bfd7d3810b5fa1b16a294236138baff981cbb85248478053ac4d3dd");
    input.push_back('x');
    EXPECT_EQ(sha512(input), "a3722b515ef40c910f2419f6e0da8ca51d410114ce6272faae64045f9e9f630e"
                             "7fa8dd5a3243c9860b899d148c3da4bc0f9e07454542604d030bb55531fe0d5b");
    while (input.size() < 128) {
        input.push_back('x');
    }
    EXPECT_EQ(sha512(input), "e2e22f8422b54b06e35c3ea30a383d1de7a8fbc27992923074103117020d8dd7"
                             "024c3ecf7d6d1a15a6de5a75ff32fb486b9e8ced4c02ffe05822bf2cb734d0e0");
}

TEST(SHA512Test, ConvenienceOverloads) {
    const byte_t data[] = {'a', 'b', 'c'};
    const const_byte_view view{data, 3};
    const byte_vector bytes{data, 3};
    EXPECT_EQ(sha512(bytes), SHA512::hash(view));
    EXPECT_EQ(sha512(string{"abc"}), SHA512::hash_hex(view));
}
