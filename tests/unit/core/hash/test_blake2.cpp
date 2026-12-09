#include <NeForce/core/hash/blake2.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(BLAKE2bTest, EmptyString) {
    EXPECT_EQ(BLAKE2b::hash_hex(const_byte_view{}), "786a02f742015903c6c6fd852552d272912f4740e15847618a86e217f71f5419"
                                                    "d25e1031afee585313896444934eb04b903a685b1448b755d56f701afe9be2ce");
}

TEST(BLAKE2bTest, Abc) {
    const byte_t data[] = {'a', 'b', 'c'};
    EXPECT_EQ(BLAKE2b::hash_hex(const_byte_view{data, 3}),
              "ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d1"
              "7d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923");
}

TEST(BLAKE2bTest, DigestSize256) {
    const byte_t data[] = {'a', 'b', 'c'};
    EXPECT_EQ(BLAKE2b::hash_hex(const_byte_view{}, 32),
              "0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8");
    EXPECT_EQ(BLAKE2b::hash_hex(const_byte_view{data, 3}, 32),
              "bddd813c634239723171ef3fee98579b94964e3bb1cb3e427262c8c068d52319");
}

TEST(BLAKE2bTest, Keyed) {
    byte_vector key;
    for (size_t i = 0; i < 64; ++i) {
        key.push_back(static_cast<byte_t>(i));
    }
    const byte_t data[] = {'a', 'b', 'c'};
    EXPECT_EQ(BLAKE2b::keyed_hash_hex(const_byte_view{data, 3}, key.view()),
              "06bbc3dedf13a31139498655251b7588ccd3bb5aaa071b2d44d8e0a04095579e"
              "d590fbfdcf941f4370ce5ce623624e7a76d33e7a8109dcda9b57d72f8f8efa51");
}

TEST(BLAKE2bTest, MultiBlock) {
    string input;
    for (size_t i = 0; i < 1000; ++i) {
        input.push_back('a');
    }
    EXPECT_EQ(blake2b(input), "d6a69459fe93fc6b9537ed4336e5099e0dcca3e97290a412500ed7a0daffb03d"
                              "80cf3650a20e0591f748e10c3c534945ee83d5f2c9722f1a68d98b8c01af23fd");
}

TEST(BLAKE2bTest, VariableDigestSize) {
    const byte_t data[] = {0x01, 0x02, 0x03, 0x04, 0x05};
    for (size_t size = 1; size <= 64; ++size) {
        EXPECT_EQ(BLAKE2b::hash(const_byte_view{data, 5}, size).size(), size);
    }
}

TEST(BLAKE2bTest, InvalidDigestSizeThrows) {
    EXPECT_THROW(BLAKE2b::hash(const_byte_view{}, 0), value_exception);
    EXPECT_THROW(BLAKE2b::hash(const_byte_view{}, 65), value_exception);
}

TEST(BLAKE2bTest, InvalidKeySizeThrows) {
    byte_vector key;
    for (size_t i = 0; i < 65; ++i) {
        key.push_back(0);
    }
    EXPECT_THROW(BLAKE2b::keyed_hash(const_byte_view{}, key.view()), value_exception);
}

TEST(BLAKE2sTest, EmptyString) {
    EXPECT_EQ(BLAKE2s::hash_hex(const_byte_view{}), "69217a3079908094e11121d042354a7c1f55b6482ca1a51e1b250dfd1ed0eef9");
}

TEST(BLAKE2sTest, Abc) {
    const byte_t data[] = {'a', 'b', 'c'};
    EXPECT_EQ(BLAKE2s::hash_hex(const_byte_view{data, 3}),
              "508c5e8c327c14e2e1a72ba34eeb452f37458b209ed63a294d999b4c86675982");
}

TEST(BLAKE2sTest, Keyed) {
    byte_vector key;
    for (size_t i = 0; i < 32; ++i) {
        key.push_back(static_cast<byte_t>(i));
    }
    const byte_t data[] = {'a', 'b', 'c'};
    EXPECT_EQ(BLAKE2s::keyed_hash_hex(const_byte_view{data, 3}, key.view()),
              "a281f725754969a702f6fe36fc591b7def866e4b70173ece402fc01c064d6b65");
}

TEST(BLAKE2sTest, VariableDigestSize) {
    const byte_t data[] = {0x01, 0x02, 0x03};
    for (size_t size = 1; size <= 32; ++size) {
        EXPECT_EQ(BLAKE2s::hash(const_byte_view{data, 3}, size).size(), size);
    }
    EXPECT_THROW(BLAKE2s::hash(const_byte_view{}, 0), value_exception);
    EXPECT_THROW(BLAKE2s::hash(const_byte_view{}, 33), value_exception);
}

TEST(BLAKE2bTest, BlockBoundaries) {
    byte_vector data;
    for (size_t i = 0; i < 129; ++i) {
        data.push_back(static_cast<byte_t>(i % 251));
    }
    EXPECT_EQ(BLAKE2b::hash_hex(const_byte_view{data.data(), 128}),
              "2319e3789c47e2daa5fe807f61bec2a1a6537fa03f19ff32e87eecbfd64b7e0e"
              "8ccff439ac333b040f19b0c4ddd11a61e24ac1fe0f10a039806c5dcc0da3d115");
    EXPECT_EQ(BLAKE2b::hash_hex(const_byte_view{data.data(), 129}),
              "f59711d44a031d5f97a9413c065d1e614c417ede998590325f49bad2fd444d3e"
              "4418be19aec4e11449ac1a57207898bc57d76a1bcf3566292c20c683a5c4648f");
    for (size_t i = 129; i < 256; ++i) {
        data.push_back(static_cast<byte_t>(i % 251));
    }
    EXPECT_EQ(BLAKE2b::hash_hex(data.view()), "93463ac058b6163eb43be3f5bb32b28541498f4e3366f1effe253ad44e1e076e"
                                              "41c3616046027c82a7124f8f4746668ad10b12e8e25a95ac8f3151df01cd5a93");
}

TEST(BLAKE2sTest, BlockBoundaries) {
    byte_vector data;
    for (size_t i = 0; i < 128; ++i) {
        data.push_back(static_cast<byte_t>(i % 251));
    }
    EXPECT_EQ(BLAKE2s::hash_hex(const_byte_view{data.data(), 64}),
              "56f34e8b96557e90c1f24b52d0c89d51086acf1b00f634cf1dde9233b8eaaa3e");
    EXPECT_EQ(BLAKE2s::hash_hex(const_byte_view{data.data(), 65}),
              "1b53ee94aaf34e4b159d48de352c7f0661d0a40edff95a0b1639b4090e974472");
    EXPECT_EQ(BLAKE2s::hash_hex(data.view()), "1fa877de67259d19863a2a34bcc6962a2b25fcbf5cbecd7ede8f1fa36688a796");
}

TEST(BLAKE2Test, KeyedEmptyMessage) {
    byte_vector key64;
    byte_vector key32;
    for (size_t i = 0; i < 64; ++i) {
        key64.push_back(static_cast<byte_t>(i));
    }
    for (size_t i = 0; i < 32; ++i) {
        key32.push_back(static_cast<byte_t>(i));
    }
    EXPECT_EQ(BLAKE2b::keyed_hash_hex(const_byte_view{}, key64.view()),
              "10ebb67700b1868efb4417987acf4690ae9d972fb7a590c2f02871799aaa4786"
              "b5e996e8f0f4eb981fc214b005f42d2ff4233499391653df7aefcbc13fc51568");
    EXPECT_EQ(BLAKE2s::keyed_hash_hex(const_byte_view{}, key32.view()),
              "48a8997da407876b3d79c0d92325ad3b89cbb754d86ab71aee047ad345fd2c49");
}

TEST(BLAKE2Test, ConvenienceKeyed) {
    const byte_t data[] = {'a', 'b', 'c'};
    const byte_t key[] = {0x01, 0x02};
    EXPECT_EQ(blake2b_keyed(const_byte_view{data, 3}, const_byte_view{key, 2}),
              BLAKE2b::keyed_hash(const_byte_view{data, 3}, const_byte_view{key, 2}));
    EXPECT_EQ(blake2s_keyed(const_byte_view{data, 3}, const_byte_view{key, 2}),
              BLAKE2s::keyed_hash(const_byte_view{data, 3}, const_byte_view{key, 2}));
}
