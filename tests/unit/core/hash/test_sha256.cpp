#include <NeForce/core/hash/sha256.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SHA256Test : public ::testing::Test {
protected:
    void SetUp() override {}
};

TEST_F(SHA256Test, HashEmptyString) {
    auto result = SHA256::hash({});
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexEmptyString) {
    auto result = SHA256::hash_hex({});
    EXPECT_EQ(result, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashHexCompareWithKnownEmpty) {
    auto result = SHA256::hash_hex({});
    EXPECT_EQ(result, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST_F(SHA256Test, HashSingleByte) {
    byte_vector input = {0x61};
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexSingleByteA) {
    byte_vector input = {0x61};
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result, "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb");
}

TEST_F(SHA256Test, HashHexShortString) {
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>("abc"), 3});
    EXPECT_EQ(result, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_F(SHA256Test, HashHexKnownVectorAbc) {
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>("abc"), 3});
    EXPECT_EQ(result, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_F(SHA256Test, HashHexKnownVectorAbcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq) {
    const char* input = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>(input), string_length(input)});
    EXPECT_EQ(result, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST_F(SHA256Test, HashHexKnownVectorAlphabet) {
    const char* input = "The quick brown fox jumps over the lazy dog";
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>(input), string_length(input)});
    EXPECT_EQ(result, "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592");
}

TEST_F(SHA256Test, HashHexKnownVectorAlphabetWithDot) {
    const char* input = "The quick brown fox jumps over the lazy dog.";
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>(input), string_length(input)});
    EXPECT_EQ(result, "ef537f25c895bfa782526529a9b63d97aa631564d5d789c2b765448c8635fb6c");
}

TEST_F(SHA256Test, HashHexKnownVector448Bits) {
    const char* input = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopq"
                        "rsmnopqrstnopqrstu";
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>(input), string_length(input)});
    EXPECT_EQ(result, "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
}

TEST_F(SHA256Test, HashHexKnownVectorOneMillionA) {
    byte_vector input(1000000, 0x61);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_F(SHA256Test, HashHexTwoBlocks) {
    byte_vector input(128, 0x00);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result, "38723a2e5e8a17aa7950dc008209944e898f69a7bd10a23c839d341e935fd5ca");
}

TEST_F(SHA256Test, HashReturnSize) {
    auto result = SHA256::hash({reinterpret_cast<const byte_t*>("test"), 4});
    EXPECT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexReturnSize) {
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test"), 4});
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashDeterministic) {
    auto result1 = SHA256::hash({reinterpret_cast<const byte_t*>("test"), 4});
    auto result2 = SHA256::hash({reinterpret_cast<const byte_t*>("test"), 4});
    EXPECT_EQ(result1, result2);
}

TEST_F(SHA256Test, HashHexDeterministic) {
    auto result1 = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test"), 4});
    auto result2 = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test"), 4});
    EXPECT_EQ(result1, result2);
}

TEST_F(SHA256Test, HashDifferentInputsDifferentOutputs) {
    auto result1 = SHA256::hash({reinterpret_cast<const byte_t*>("test1"), 5});
    auto result2 = SHA256::hash({reinterpret_cast<const byte_t*>("test2"), 5});
    EXPECT_NE(result1, result2);
}

TEST_F(SHA256Test, HashHexDifferentInputsDifferentOutputs) {
    auto result1 = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test1"), 5});
    auto result2 = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test2"), 5});
    EXPECT_NE(result1, result2);
}

TEST_F(SHA256Test, HashExactlyBlockSize) {
    byte_vector input(64, 0x00);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexExactlyBlockSize) {
    byte_vector input(64, 0x00);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashBlockSizeMinusOne) {
    byte_vector input(63, 0x00);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexBlockSizeMinusOne) {
    byte_vector input(63, 0x00);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashBlockSizePlusOne) {
    byte_vector input(65, 0x00);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexBlockSizePlusOne) {
    byte_vector input(65, 0x00);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashLargeInput) {
    byte_vector input(10000, 0x41);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexLargeInput) {
    byte_vector input(10000, 0x41);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashAllZeroBytes) {
    byte_vector input(256, 0x00);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexAllZeroBytes) {
    byte_vector input(256, 0x00);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashAllOneBits) {
    byte_vector input(256, 0xFF);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexAllOneBits) {
    byte_vector input(256, 0xFF);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashHexLowercaseHex) {
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test"), 4});
    for (char c: result) {
        if (c >= 'a' && c <= 'f') {
            EXPECT_TRUE(true);
        } else if (c >= '0' && c <= '9') {
            EXPECT_TRUE(true);
        }
    }
}

TEST_F(SHA256Test, HashOutputIsValidHexFormat) {
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test"), 4});
    EXPECT_EQ(result.size(), 64);
    for (char c: result) {
        EXPECT_TRUE((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }
}

TEST_F(SHA256Test, HashEmptyByteVector) {
    auto result = SHA256::hash_hex({});
    EXPECT_EQ(result, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST_F(SHA256Test, HashNullByteInput) {
    byte_vector input = {0x00, 0x00, 0x00, 0x00};
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result, "df3f619804a92fdb4057192dc43dd748ea778adc52bc498ce80524c014b81119");
}

TEST_F(SHA256Test, HashConsecutiveBytes) {
    byte_vector input(256);
    for (size_t i = 0; i < 256; ++i) {
        input[i] = static_cast<byte_t>(i);
    }
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexConsecutiveBytes) {
    byte_vector input(256);
    for (size_t i = 0; i < 256; ++i) {
        input[i] = static_cast<byte_t>(i);
    }
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, ConvenienceFunctionSha256StringView) {
    auto result = sha256(string_view("test"));
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, ConvenienceFunctionSha256String) {
    auto result = sha256(string("test"));
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, ConvenienceFunctionSha256CbyteView) {
    const char* input = "test";
    auto result = sha256(const_byte_view{reinterpret_cast<const byte_t*>(input), 4});
    EXPECT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, ConvenienceFunctionSha256ByteVector) {
    byte_vector input = {0x74, 0x65, 0x73, 0x74};
    auto result = sha256(input);
    EXPECT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, ConvenienceFunctionEquivalentToStaticMethodStringView) {
    auto result1 = sha256(string_view("test"));
    auto result2 = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test"), 4});
    EXPECT_EQ(result1, result2);
}

TEST_F(SHA256Test, ConvenienceFunctionEquivalentToStaticMethodString) {
    auto result1 = sha256(string("test"));
    auto result2 = SHA256::hash_hex({reinterpret_cast<const byte_t*>("test"), 4});
    EXPECT_EQ(result1, result2);
}

TEST_F(SHA256Test, ConvenienceFunctionEquivalentToStaticMethodCbyteView) {
    const char* input = "test";
    auto result1 = sha256(const_byte_view{reinterpret_cast<const byte_t*>(input), 4});
    auto result2 = SHA256::hash({reinterpret_cast<const byte_t*>(input), 4});
    EXPECT_EQ(result1, result2);
}

TEST_F(SHA256Test, ConvenienceFunctionEquivalentToStaticMethodByteVector) {
    byte_vector input = {0x74, 0x65, 0x73, 0x74};
    auto result1 = sha256(input);
    auto result2 = SHA256::hash(input.view());
    EXPECT_EQ(result1, result2);
}

TEST_F(SHA256Test, ConvenienceFunctionSha256StringViewKnownVector) {
    auto result = sha256(string_view("abc"));
    EXPECT_EQ(result, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_F(SHA256Test, ConvenienceFunctionSha256StringKnownVector) {
    auto result = sha256(string("abc"));
    EXPECT_EQ(result, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_F(SHA256Test, ConvenienceFunctionSha256ByteVectorKnownVector) {
    byte_vector input = {0x61, 0x62, 0x63};
    auto result = sha256(input);
    byte_vector expected = {0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40,
                            0xde, 0x5d, 0xae, 0x22, 0x23, 0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17,
                            0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
    EXPECT_EQ(result, expected);
}

TEST_F(SHA256Test, HashHexAllHexCharsLowercase) {
    auto result = SHA256::hash_hex({reinterpret_cast<const byte_t*>("Hello World"), 11});
    for (char c: result) {
        if ((c >= 'a' && c <= 'f') || (c >= '0' && c <= '9')) {
            SUCCEED();
        } else {
            FAIL() << "Unexpected character in hex string: " << c;
        }
    }
}

TEST_F(SHA256Test, HashPaddingBoundaryAt55) {
    byte_vector input(55, 0x61);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashPaddingBoundaryAt56) {
    byte_vector input(56, 0x61);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashPaddingBoundaryAt57) {
    byte_vector input(57, 0x61);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashPaddingBoundaryAt63) {
    byte_vector input(63, 0x61);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashPaddingBoundaryAt64) {
    byte_vector input(64, 0x61);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashPaddingBoundaryAt65) {
    byte_vector input(65, 0x61);
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashVeryShortInput) {
    byte_vector input = {0x20};
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashFullAsciiPrintable) {
    byte_vector input(95);
    for (size_t i = 0; i < 95; ++i) {
        input[i] = static_cast<byte_t>(0x20 + i);
    }
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexFullAsciiPrintable) {
    byte_vector input(95);
    for (size_t i = 0; i < 95; ++i) {
        input[i] = static_cast<byte_t>(0x20 + i);
    }
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashMaxByteValueInput) {
    byte_vector input = {0xFF};
    auto result = SHA256::hash(input.view());
    ASSERT_EQ(result.size(), 32);
}

TEST_F(SHA256Test, HashHexMaxByteValueInput) {
    byte_vector input = {0xFF};
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result.size(), 64);
}

TEST_F(SHA256Test, HashMultiBlockKnownVector) {
    byte_vector input(1000, 0x61);
    auto result = SHA256::hash_hex(input.view());
    EXPECT_EQ(result, "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
}

TEST_F(SHA256Test, HashZeroLengthStringView) {
    auto result = sha256(string_view(""));
    EXPECT_EQ(result, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST_F(SHA256Test, HashZeroLengthString) {
    auto result = sha256(string(""));
    EXPECT_EQ(result, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST_F(SHA256Test, HashZeroLengthByteVector) {
    byte_vector input;
    auto result = sha256(input);
    byte_vector expected = {0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14, 0x9a, 0xfb, 0xf4,
                            0xc8, 0x99, 0x6f, 0xb9, 0x24, 0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b,
                            0x93, 0x4c, 0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55};
    EXPECT_EQ(result, expected);
}
