#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(AES128Test, EncryptEcbMatchesFips197KnownVector) {
    const byte_vector key = from_hex("000102030405060708090a0b0c0d0e0f").value();
    const byte_vector plaintext = from_hex("00112233445566778899aabbccddeeff").value();
    const auto ciphertext = AES128::encrypt_ecb(plaintext.view(), key.view());
    EXPECT_EQ(ciphertext, from_hex("69c4e0d86a7b0430d8cdb78070b4c55a").value());
}

TEST(AES128Test, DecryptEcbMatchesFips197KnownVector) {
    const byte_vector key = from_hex("000102030405060708090a0b0c0d0e0f").value();
    const byte_vector ciphertext = from_hex("69c4e0d86a7b0430d8cdb78070b4c55a").value();
    const auto plaintext = AES128::decrypt_ecb(ciphertext.view(), key.view());
    EXPECT_EQ(plaintext, from_hex("00112233445566778899aabbccddeeff").value());
}

TEST(AES128Test, EncryptEcbMatchesSp80038aMultiBlock) {
    const byte_vector key = from_hex("2b7e151628aed2a6abf7158809cf4f3c").value();
    const byte_vector plaintext = from_hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
                                           "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710")
                                          .value();
    const auto ciphertext = AES128::encrypt_ecb(plaintext.view(), key.view());
    EXPECT_EQ(ciphertext, from_hex("3ad77bb40d7a3660a89ecaf32466ef97f5d3d58503b9699de785895a96fdbaaf"
                                   "43b1cd7f598ece23881b00e3ed0306887b0c785e27e8ad3f8223207104725dd4")
                                  .value());
}

TEST(AES128Test, DecryptEcbMatchesSp80038aMultiBlock) {
    const byte_vector key = from_hex("2b7e151628aed2a6abf7158809cf4f3c").value();
    const byte_vector ciphertext = from_hex("3ad77bb40d7a3660a89ecaf32466ef97f5d3d58503b9699de785895a96fdbaaf"
                                            "43b1cd7f598ece23881b00e3ed0306887b0c785e27e8ad3f8223207104725dd4")
                                           .value();
    const auto plaintext = AES128::decrypt_ecb(ciphertext.view(), key.view());
    EXPECT_EQ(plaintext, from_hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
                                  "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710")
                                 .value());
}

TEST(AES128Test, RoundtripSingleBlock) {
    byte_vector key(16);
    byte_vector plaintext(16);
    for (size_t i = 0; i < 16; ++i) {
        key[i] = static_cast<byte_t>(i * 7 + 1);
        plaintext[i] = static_cast<byte_t>(i * 13 + 5);
    }

    const auto ciphertext = AES128::encrypt_ecb(plaintext.view(), key.view());
    EXPECT_NE(ciphertext, plaintext);
    EXPECT_EQ(AES128::decrypt_ecb(ciphertext.view(), key.view()), plaintext);
}

TEST(AES128Test, EmptyInputProducesEmptyOutput) {
    const byte_vector key(16, 0x11);
    EXPECT_TRUE(AES128::encrypt_ecb(const_byte_view{}, key.view()).empty());
    EXPECT_TRUE(AES128::decrypt_ecb(const_byte_view{}, key.view()).empty());
}

TEST(AES128Test, RejectsInvalidKeySize) {
    const byte_vector data(16, 0x22);
    const byte_vector key(32, 0x33);
    EXPECT_THROW(AES128::encrypt_ecb(data.view(), key.view()), value_exception);
    EXPECT_THROW(AES128::decrypt_ecb(data.view(), key.view()), value_exception);
}

TEST(AES128Test, RejectsUnalignedData) {
    const byte_vector data(15, 0x22);
    const byte_vector key(16, 0x33);
    EXPECT_THROW(AES128::encrypt_ecb(data.view(), key.view()), value_exception);
    EXPECT_THROW(AES128::decrypt_ecb(data.view(), key.view()), value_exception);
}
