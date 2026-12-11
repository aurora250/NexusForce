#include <NeForce/core/hash/shake256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SHAKE256Test, EmptyInputShortOutput) {
    EXPECT_EQ(shake256_hex(const_byte_view{}, 32), "46b9dd2b0ba88d13233b3feb743eeb243fcd52ea62b81b82b50c27646ed5762f");
}

TEST(SHAKE256Test, EmptyInputExtendedOutput) {
    EXPECT_EQ(shake256_hex(const_byte_view{}, 200),
              "46b9dd2b0ba88d13233b3feb743eeb243fcd52ea62b81b82b50c27646ed5762fd75dc4ddd8c0f200cb05019d67b592f6"
              "fc821c49479ab48640292eacb3b7c4be141e96616fb13957692cc7edd0b45ae3dc07223c8e92937bef84bc0eab862853"
              "349ec75546f58fb7c2775c38462c5010d846c185c15111e595522a6bcd16cf86f3d122109e3b1fdd943b6aec468a2d62"
              "1a7c06c6a957c62b54dafc3be87567d677231395f6147293b68ceab7a9e0c58d864e8efde4e1b9a46cbe854713672f5c"
              "aaae314ed9083dab");
}

TEST(SHAKE256Test, HashAbc) {
    const byte_t data[] = {'a', 'b', 'c'};
    EXPECT_EQ(shake256_hex(const_byte_view{data, 3}, 64),
              "483366601360a8771c6863080cc4114d8db44530f8f1e1ee4f94ea37e78b5739d5a15bef186a5386c75744c0527e1faa"
              "9f8726e462a12a4feb06bd8801e751e4");
}

TEST(SHAKE256Test, FullRateBlockInput) {
    byte_vector input;
    input.resize(136);
    EXPECT_EQ(shake256_hex(input.view(), 32), "ea947b835fec1f9b0a7eabba901deb7881fd9999a1cbd5ccbb5a9afab7f6fe70");
}

TEST(SHAKE256Test, MultiBlockAbsorbAndSqueeze) {
    byte_vector input;
    for (size_t i = 0; i < 200; ++i) {
        input.push_back(static_cast<byte_t>(i));
    }
    EXPECT_EQ(to_hex(SHAKE256::hash(input.view(), 114)),
              "4ee1ca03272b05d3bfb1e1c79a967f823b9fc5e4bb3987b1ba9e9cb5afb07a5ee3a07fbd457a94364964a841e7f466e5"
              "a022e21ab7f673c18ba98cdb1d5aecfae62268b068f1e4bf9ee9853bcce08dcd491c629aa218b60d3d453e83a554eb17"
              "6cfef9729e99ff3a8127c49e3c3cf19ad260");
}

TEST(SHAKE256Test, OutputLengths) {
    EXPECT_TRUE(SHAKE256::hash(const_byte_view{}, 0).empty());
    EXPECT_EQ(SHAKE256::hash(const_byte_view{}, 1).size(), static_cast<size_t>(1));
    EXPECT_EQ(SHAKE256::hash(const_byte_view{}, 137).size(), static_cast<size_t>(137));
    EXPECT_EQ(SHAKE256::hash_hex(const_byte_view{}, 7).size(), static_cast<size_t>(14));
}

TEST(SHAKE256Test, PrefixConsistency) {
    const byte_vector short_output = SHAKE256::hash(const_byte_view{}, 32);
    const byte_vector long_output = SHAKE256::hash(const_byte_view{}, 200);
    EXPECT_EQ(byte_vector(long_output.begin(), long_output.begin() + 32), short_output);
}
