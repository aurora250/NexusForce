#include <NeForce/core/encrypt/aes256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class AES256Test : public ::testing::Test {
protected:
    byte_vector key_32;
    byte_vector iv_16;
    byte_vector iv_12;

    void SetUp() override {
        key_32.resize(32);
        for (size_t i = 0; i < 32; ++i) {
            key_32[i] = static_cast<byte_t>(i);
        }

        iv_16.resize(16);
        for (size_t i = 0; i < 16; ++i) {
            iv_16[i] = static_cast<byte_t>(i + 0x10);
        }

        iv_12.resize(12);
        for (size_t i = 0; i < 12; ++i) {
            iv_12[i] = static_cast<byte_t>(i + 0x20);
        }
    }
};

TEST_F(AES256Test, EncryptEcbSingleBlockKnownVector) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t plaintext[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                                0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    const byte_t expected[] = {0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf,
                               0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89};

    auto encrypted = AES256::encrypt_ecb(const_byte_view{plaintext, 16}, const_byte_view{key_bytes, 32});
    EXPECT_EQ(encrypted.size(), 16);
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(encrypted[i], expected[i]) << "Byte mismatch at index " << i;
    }
}

TEST_F(AES256Test, DecryptEcbSingleBlockKnownVector) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t ciphertext[] = {0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf,
                                 0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89};
    const byte_t expected[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                               0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};

    auto decrypted = AES256::decrypt_ecb(const_byte_view{ciphertext, 16}, const_byte_view{key_bytes, 32});
    EXPECT_EQ(decrypted.size(), 16);
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(decrypted[i], expected[i]) << "Byte mismatch at index " << i;
    }
}

TEST_F(AES256Test, EncryptEcbAllZeroKeyTestVector) {
    const byte_t key_bytes[32] = {0};
    const byte_t plaintext[16] = {0};
    const byte_t expected[] = {0xDC, 0x95, 0xC0, 0x78, 0xA2, 0x40, 0x89, 0x89,
                               0xAD, 0x48, 0xA2, 0x14, 0x92, 0x84, 0x20, 0x87};

    auto encrypted = AES256::encrypt_ecb(const_byte_view{plaintext, 16}, const_byte_view{key_bytes, 32});
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(encrypted[i], expected[i]);
    }
}

TEST_F(AES256Test, DecryptEcbAllZeroKeyTestVector) {
    const byte_t key_bytes[32] = {0};
    const byte_t ciphertext[] = {0xDC, 0x95, 0xC0, 0x78, 0xA2, 0x40, 0x89, 0x89,
                                 0xAD, 0x48, 0xA2, 0x14, 0x92, 0x84, 0x20, 0x87};
    const byte_t expected[16] = {0};

    auto decrypted = AES256::decrypt_ecb(const_byte_view{ciphertext, 16}, const_byte_view{key_bytes, 32});
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(decrypted[i], expected[i]);
    }
}

TEST_F(AES256Test, EncryptEcbTwoBlocksKnownVector) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t plaintext[32] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa,
                                  0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
                                  0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    const byte_t expected[] = {0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf, 0xea, 0xfc, 0x49,
                               0x90, 0x4b, 0x49, 0x60, 0x89, 0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67,
                               0x45, 0xbf, 0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89};

    auto encrypted = AES256::encrypt_ecb(const_byte_view{plaintext, 32}, const_byte_view{key_bytes, 32});
    for (size_t i = 0; i < 32; ++i) {
        EXPECT_EQ(encrypted[i], expected[i]);
    }
}

TEST_F(AES256Test, EncryptDecryptEcbPkcs7Roundtrip) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};

    const char* plaintext = "Hello, AES-256!";
    const size_t plain_len = 15;

    const_byte_view data{reinterpret_cast<const byte_t*>(plaintext), plain_len};
    const_byte_view key_view{key_bytes, 32};

    auto encrypted = AES256::encrypt_ecb_pkcs7(data, key_view);
    EXPECT_EQ(encrypted.size(), 16);

    auto decrypted = AES256::decrypt_ecb_pkcs7(encrypted.view(), key_view);
    EXPECT_EQ(decrypted.size(), plain_len);

    for (size_t i = 0; i < plain_len; ++i) {
        EXPECT_EQ(decrypted[i], static_cast<byte_t>(plaintext[i])) << "Mismatch at byte " << i;
    }
}

TEST_F(AES256Test, EncryptDecryptEcbPkcs7VariousSizes) {
    const byte_t key_bytes[32] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                  0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                  0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const_byte_view key_view{key_bytes, 32};

    const vector<size_t> test_sizes = {1, 15, 16, 17, 31, 32, 33};

    for (size_t size: test_sizes) {
        byte_vector test_data(size);
        for (size_t i = 0; i < size; ++i) {
            test_data[i] = static_cast<byte_t>(i & 0xFF);
        }

        auto encrypted = AES256::encrypt_ecb_pkcs7(test_data.view(), key_view);
        EXPECT_EQ(encrypted.size() % 16, 0);
        EXPECT_GT(encrypted.size(), size);
        EXPECT_LE(encrypted.size(), size + 16);

        auto decrypted = AES256::decrypt_ecb_pkcs7(encrypted.view(), key_view);
        EXPECT_EQ(decrypted.size(), size);
        EXPECT_TRUE(equal(decrypted.begin(), decrypted.end(), test_data.begin()));
    }
}

TEST_F(AES256Test, DecryptEcbPkcs7Roundtrip) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const char* plaintext = "Hello, AES-256!";
    const size_t plain_len = 15;

    const_byte_view data{reinterpret_cast<const byte_t*>(plaintext), plain_len};
    const_byte_view key_view{key_bytes, 32};

    auto encrypted = AES256::encrypt_ecb_pkcs7(data, key_view);
    auto decrypted = AES256::decrypt_ecb_pkcs7(encrypted.view(), key_view);

    EXPECT_EQ(decrypted.size(), plain_len);
    for (size_t i = 0; i < plain_len; ++i) {
        EXPECT_EQ(decrypted[i], static_cast<byte_t>(plaintext[i]));
    }
}

TEST_F(AES256Test, EncryptEcbHexRoundtrip) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    string_view plaintext = "Hello, AES-256!";

    auto encrypted = AES256::encrypt_ecb_hex(plaintext, key_hex);
    auto decrypted = AES256::decrypt_ecb_hex(encrypted.view(), key_hex);

    EXPECT_EQ(decrypted, plaintext);
}

TEST_F(AES256Test, DecryptEcbHexRoundtrip) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    string_view plaintext = "Test message 123";

    auto encrypted = AES256::encrypt_ecb_hex(plaintext, key_hex);
    auto decrypted = AES256::decrypt_ecb_hex(encrypted.view(), key_hex);

    EXPECT_EQ(decrypted, plaintext);
}

TEST_F(AES256Test, EncryptEcbHexEmptyRoundtrip) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

    auto encrypted = AES256::encrypt_ecb_hex("", key_hex);
    auto decrypted = AES256::decrypt_ecb_hex(encrypted.view(), key_hex);

    EXPECT_EQ(decrypted, "");
}

TEST_F(AES256Test, DecryptEcbHexEmptyRoundtrip) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

    auto encrypted = AES256::encrypt_ecb_hex("", key_hex);
    auto decrypted = AES256::decrypt_ecb_hex(encrypted.view(), key_hex);

    EXPECT_EQ(decrypted, "");
}

TEST_F(AES256Test, EncryptCbcRoundtrip) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                               0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};

    byte_t plaintext[32];
    for (size_t i = 0; i < 32; ++i) {
        plaintext[i] = static_cast<byte_t>(i);
    }

    const_byte_view data{plaintext, 32};
    auto encrypted = AES256::encrypt_cbc(data, const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 16});
    auto decrypted =
            AES256::decrypt_cbc(encrypted.view(), const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 16});

    EXPECT_EQ(decrypted.size(), 32);
    for (size_t i = 0; i < 32; ++i) {
        EXPECT_EQ(decrypted[i], plaintext[i]);
    }
}

TEST_F(AES256Test, DecryptCbcRoundtrip) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                               0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    byte_t plaintext[32];
    for (size_t i = 0; i < 32; ++i) {
        plaintext[i] = static_cast<byte_t>(i);
    }

    auto encrypted = AES256::encrypt_cbc(const_byte_view{plaintext, 32}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 16});
    auto decrypted =
            AES256::decrypt_cbc(encrypted.view(), const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 16});

    EXPECT_EQ(decrypted.size(), 32);
    for (size_t i = 0; i < 32; ++i) {
        EXPECT_EQ(decrypted[i], plaintext[i]);
    }
}

TEST_F(AES256Test, EncryptCbcPkcs7Roundtrip) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                               0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const char* plaintext = "Hello, AES-256!";
    const size_t plain_len = 15;

    const_byte_view data{reinterpret_cast<const byte_t*>(plaintext), plain_len};
    auto encrypted = AES256::encrypt_cbc_pkcs7(data, const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 16});
    auto decrypted =
            AES256::decrypt_cbc_pkcs7(encrypted.view(), const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 16});

    EXPECT_EQ(decrypted.size(), plain_len);
    for (size_t i = 0; i < plain_len; ++i) {
        EXPECT_EQ(decrypted[i], static_cast<byte_t>(plaintext[i]));
    }
}

TEST_F(AES256Test, DecryptCbcPkcs7Roundtrip) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                               0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const char* plaintext = "Another test!";
    const size_t plain_len = 13;

    auto encrypted = AES256::encrypt_cbc_pkcs7(const_byte_view{reinterpret_cast<const byte_t*>(plaintext), plain_len},
                                               const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 16});
    auto decrypted =
            AES256::decrypt_cbc_pkcs7(encrypted.view(), const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 16});

    EXPECT_EQ(decrypted.size(), plain_len);
    for (size_t i = 0; i < plain_len; ++i) {
        EXPECT_EQ(decrypted[i], static_cast<byte_t>(plaintext[i]));
    }
}

TEST_F(AES256Test, EncryptGcmKnownVectorTest1) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t plaintext[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f};
    const byte_t aad[] = {0x41, 0x55, 0x54, 0x48};
    const byte_t expected_ciphertext[] = {0x9a, 0x5f, 0xca, 0x1c, 0x03};
    const byte_t expected_tag[] = {0x7a, 0x80, 0x98, 0x3c, 0x35, 0x41, 0x5d, 0xeb,
                                   0xd6, 0xc8, 0xe3, 0x20, 0x13, 0xd3, 0xac, 0x34};

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(const_byte_view{plaintext, 5}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, const_byte_view{aad, 4}, tag, 16);
    EXPECT_EQ(encrypted.size(), 5);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
}

TEST_F(AES256Test, EncryptGcmKnownVector64Bytes) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t aad[] = {0x41, 0x55, 0x54, 0x48};
    const byte_t expected_ciphertext[] = {0xd2, 0x3b, 0xa4, 0x73, 0x68, 0x9d, 0x1c, 0x09, 0x12, 0x75, 0x48, 0xc5, 0xcd,
                                          0x15, 0xfa, 0xf6, 0xc0, 0x58, 0xfe, 0x8f, 0x93, 0x95, 0x75, 0xf9, 0x74, 0xef,
                                          0x76, 0x09, 0x55, 0x97, 0x40, 0x16, 0x55, 0xaf, 0xc7, 0x27, 0xaa, 0x00, 0x13,
                                          0xfd, 0x3c, 0xd4, 0x44, 0xb9, 0x74, 0x24, 0x31, 0xe7, 0xd2, 0x1b, 0xde, 0xbd,
                                          0xae, 0x09, 0x1b, 0x56, 0xf6, 0x5b, 0x45, 0x26, 0x70, 0x8f, 0x34, 0xe2};
    const byte_t expected_tag[] = {0x9d, 0x3d, 0x31, 0xc2, 0x81, 0xfc, 0x80, 0x25,
                                   0x51, 0x29, 0xde, 0x2c, 0x78, 0xc4, 0xba, 0x67};

    byte_vector plaintext(64);
    for (size_t i = 0; i < plaintext.size(); ++i) {
        plaintext[i] = static_cast<byte_t>(i);
    }

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(plaintext.view(), const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, const_byte_view{aad, 4}, tag, 16);
    ASSERT_EQ(encrypted.size(), 64);
    for (size_t i = 0; i < 64; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
    auto decrypted =
            AES256::decrypt_gcm(encrypted.view(), const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 12},
                                const_byte_view{aad, 4}, const_byte_view{tag, 16}, 16);
    for (size_t i = 0; i < 64; ++i) {
        EXPECT_EQ(decrypted[i], plaintext[i]);
    }
}

TEST_F(AES256Test, EncryptGcmKnownVector144Bytes) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t aad[] = {0x41, 0x55, 0x54, 0x48};
    const byte_t expected_ciphertext[] = {
            0xd2, 0x3b, 0xa4, 0x73, 0x68, 0x9d, 0x1c, 0x09, 0x12, 0x75, 0x48, 0xc5, 0xcd, 0x15, 0xfa, 0xf6, 0xc0, 0x58,
            0xfe, 0x8f, 0x93, 0x95, 0x75, 0xf9, 0x74, 0xef, 0x76, 0x09, 0x55, 0x97, 0x40, 0x16, 0x55, 0xaf, 0xc7, 0x27,
            0xaa, 0x00, 0x13, 0xfd, 0x3c, 0xd4, 0x44, 0xb9, 0x74, 0x24, 0x31, 0xe7, 0xd2, 0x1b, 0xde, 0xbd, 0xae, 0x09,
            0x1b, 0x56, 0xf6, 0x5b, 0x45, 0x26, 0x70, 0x8f, 0x34, 0xe2, 0x98, 0x67, 0x8f, 0x48, 0xd2, 0xd2, 0xa3, 0xd1,
            0xc3, 0x23, 0xa3, 0x6c, 0xf7, 0x10, 0x77, 0x2e, 0x85, 0xc6, 0x61, 0x57, 0xe3, 0xae, 0xd0, 0x49, 0x97, 0x16,
            0x98, 0x71, 0x46, 0x41, 0xc0, 0x83, 0x62, 0x35, 0x4c, 0x35, 0xac, 0x21, 0xf8, 0x94, 0xa1, 0xf5, 0xce, 0x6c,
            0xcf, 0x9b, 0xa3, 0x7c, 0x00, 0xe0, 0xfd, 0x31, 0xe5, 0xab, 0xd9, 0x7a, 0x28, 0x8b, 0x7d, 0x74, 0x89, 0xfa,
            0xfc, 0x57, 0xbc, 0x65, 0xff, 0x1d, 0xbf, 0x6b, 0x85, 0x36, 0xed, 0x06, 0x28, 0xe1, 0x82, 0xb2, 0x92, 0x29};
    const byte_t expected_tag[] = {0x37, 0x5e, 0x6e, 0x14, 0x5e, 0xad, 0xea, 0x41,
                                   0xd5, 0x0d, 0xcb, 0x3c, 0x1d, 0x08, 0x80, 0x13};

    byte_vector plaintext(144);
    for (size_t i = 0; i < plaintext.size(); ++i) {
        plaintext[i] = static_cast<byte_t>(i);
    }

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(plaintext.view(), const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, const_byte_view{aad, 4}, tag, 16);
    ASSERT_EQ(encrypted.size(), 144);
    for (size_t i = 0; i < 144; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
    auto decrypted =
            AES256::decrypt_gcm(encrypted.view(), const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 12},
                                const_byte_view{aad, 4}, const_byte_view{tag, 16}, 16);
    for (size_t i = 0; i < 144; ++i) {
        EXPECT_EQ(decrypted[i], plaintext[i]);
    }
}

TEST_F(AES256Test, DecryptGcmKnownVectorTest1) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t ciphertext[] = {0x9a, 0x5f, 0xca, 0x1c, 0x03};
    const byte_t aad[] = {0x41, 0x55, 0x54, 0x48};
    const byte_t tag[] = {0x7a, 0x80, 0x98, 0x3c, 0x35, 0x41, 0x5d, 0xeb,
                          0xd6, 0xc8, 0xe3, 0x20, 0x13, 0xd3, 0xac, 0x34};
    const byte_t expected_plaintext[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f};

    auto decrypted =
            AES256::decrypt_gcm(const_byte_view{ciphertext, 5}, const_byte_view{key_bytes, 32},
                                const_byte_view{iv_bytes, 12}, const_byte_view{aad, 4}, const_byte_view{tag, 16}, 16);
    EXPECT_EQ(decrypted.size(), 5);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(decrypted[i], expected_plaintext[i]);
    }
}

TEST_F(AES256Test, DecryptGcmWrongTagTest) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t ciphertext[] = {0x9a, 0x5f, 0xca, 0x1c, 0x03};
    const byte_t aad[] = {0x41, 0x55, 0x54, 0x48};

    const byte_t wrong_tag[] = {0x7a, 0x80, 0x98, 0x3c, 0x35, 0x41, 0x5d, 0xeb,
                                0xd6, 0xc8, 0xe3, 0x20, 0x13, 0xd3, 0xac, 0x00};

    EXPECT_THROW(
            {
                auto decrypted = AES256::decrypt_gcm(const_byte_view{ciphertext, 5}, const_byte_view{key_bytes, 32},
                                                     const_byte_view{iv_bytes, 12}, const_byte_view{aad, 4},
                                                     const_byte_view{wrong_tag, 16}, 16);
            },
            value_exception);
}

TEST_F(AES256Test, DecryptGcmWrongCiphertextTest) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};

    const byte_t wrong_ciphertext[] = {0x00, 0x5f, 0xca, 0x1c, 0x03};
    const byte_t aad[] = {0x41, 0x55, 0x54, 0x48};
    const byte_t tag[] = {0x7a, 0x80, 0x98, 0x3c, 0x35, 0x41, 0x5d, 0xeb,
                          0xd6, 0xc8, 0xe3, 0x20, 0x13, 0xd3, 0xac, 0x34};

    EXPECT_THROW(
            {
                auto decrypted = AES256::decrypt_gcm(const_byte_view{wrong_ciphertext, 5},
                                                     const_byte_view{key_bytes, 32}, const_byte_view{iv_bytes, 12},
                                                     const_byte_view{aad, 4}, const_byte_view{tag, 16}, 16);
            },
            value_exception);
}

TEST_F(AES256Test, EncryptGcmKnownVectorNoAad) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t plaintext[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f, 0x20, 0x57, 0x6f, 0x72, 0x6c, 0x64};
    const byte_t expected_ciphertext[] = {0x9a, 0x5f, 0xca, 0x1c, 0x03, 0xb8, 0x4d, 0x61, 0x68, 0x10, 0x26};
    const byte_t expected_tag[] = {0xe7, 0xf3, 0x55, 0xe4, 0xfe, 0x72, 0x30, 0x50,
                                   0xc6, 0x67, 0x54, 0xe3, 0x4e, 0xc9, 0x2f, 0x88};

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(const_byte_view{plaintext, 11}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, {}, tag, 16);
    EXPECT_EQ(encrypted.size(), 11);
    for (size_t i = 0; i < 11; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
}

TEST_F(AES256Test, EncryptGcmTagLength12) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t plaintext[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f};
    const byte_t expected_ciphertext[] = {0x9a, 0x5f, 0xca, 0x1c, 0x03};
    const byte_t expected_tag[] = {0x0a, 0xca, 0xd6, 0xf5, 0x5c, 0xdc, 0x52, 0xbf, 0x27, 0xbe, 0xab, 0x7e};

    byte_t tag[12];
    auto encrypted = AES256::encrypt_gcm(const_byte_view{plaintext, 5}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, {}, tag, 12);
    EXPECT_EQ(encrypted.size(), 5);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 12; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
}

TEST_F(AES256Test, DecryptGcmTagLength12) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t ciphertext[] = {0x9a, 0x5f, 0xca, 0x1c, 0x03};
    const byte_t tag[] = {0x0a, 0xca, 0xd6, 0xf5, 0x5c, 0xdc, 0x52, 0xbf, 0x27, 0xbe, 0xab, 0x7e};
    const byte_t expected_plaintext[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f};

    auto decrypted = AES256::decrypt_gcm(const_byte_view{ciphertext, 5}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, {}, const_byte_view{tag, 12}, 12);
    EXPECT_EQ(decrypted.size(), 5);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(decrypted[i], expected_plaintext[i]);
    }
}

TEST_F(AES256Test, EncryptGcmNon12ByteIv) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
                               0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f};
    const byte_t plaintext[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f};
    const byte_t expected_ciphertext[] = {0x83, 0xa9, 0xc8, 0x8a, 0x73};
    const byte_t expected_tag[] = {0xc9, 0xec, 0xaf, 0x31, 0x88, 0x1a, 0x3d, 0xbd,
                                   0x7f, 0x86, 0xe1, 0xb0, 0xb3, 0x53, 0xe0, 0x88};

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(const_byte_view{plaintext, 5}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 16}, {}, tag, 16);
    EXPECT_EQ(encrypted.size(), 5);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
}

TEST_F(AES256Test, DecryptGcmNon12ByteIv) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
                               0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f};
    const byte_t ciphertext[] = {0x83, 0xa9, 0xc8, 0x8a, 0x73};
    const byte_t tag[] = {0xc9, 0xec, 0xaf, 0x31, 0x88, 0x1a, 0x3d, 0xbd,
                          0x7f, 0x86, 0xe1, 0xb0, 0xb3, 0x53, 0xe0, 0x88};
    const byte_t expected_plaintext[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f};

    auto decrypted = AES256::decrypt_gcm(const_byte_view{ciphertext, 5}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 16}, {}, const_byte_view{tag, 16}, 16);
    EXPECT_EQ(decrypted.size(), 5);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(decrypted[i], expected_plaintext[i]);
    }
}

TEST_F(AES256Test, EncryptGcmAllZeroKeyAndIv) {
    const byte_t key_bytes[32] = {0};
    const byte_t iv_bytes[12] = {0};
    const byte_t plaintext[16] = {0};
    const byte_t expected_ciphertext[] = {0xce, 0xa7, 0x40, 0x3d, 0x4d, 0x60, 0x6b, 0x6e,
                                          0x07, 0x4e, 0xc5, 0xd3, 0xba, 0xf3, 0x9d, 0x18};
    const byte_t expected_tag[] = {0xd0, 0xd1, 0xc8, 0xa7, 0x99, 0x99, 0x6b, 0xf0,
                                   0x26, 0x5b, 0x98, 0xb5, 0xd4, 0x8a, 0xb9, 0x19};

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(const_byte_view{plaintext, 16}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, {}, tag, 16);
    EXPECT_EQ(encrypted.size(), 16);
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
}

TEST_F(AES256Test, EncryptEcbKnownVectorNist) {
    const byte_t key_bytes[] = {0x60, 0x3d, 0xeb, 0x10, 0x15, 0xca, 0x71, 0xbe, 0x2b, 0x73, 0xae,
                                0xf0, 0x85, 0x7d, 0x77, 0x81, 0x1f, 0x35, 0x2c, 0x07, 0x3b, 0x61,
                                0x08, 0xd7, 0x2d, 0x98, 0x10, 0xa3, 0x09, 0x14, 0xdf, 0xf4};
    const byte_t plaintext[] = {0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96,
                                0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a};
    const byte_t expected[] = {0xf3, 0xee, 0xd1, 0xbd, 0xb5, 0xd2, 0xa0, 0x3c,
                               0x06, 0x4b, 0x5a, 0x7e, 0x3d, 0xb1, 0x81, 0xf8};

    auto encrypted = AES256::encrypt_ecb(const_byte_view{plaintext, 16}, const_byte_view{key_bytes, 32});
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(encrypted[i], expected[i]);
    }
}

TEST_F(AES256Test, EncryptCbcKnownVectorNist) {
    const byte_t key_bytes[] = {0x60, 0x3d, 0xeb, 0x10, 0x15, 0xca, 0x71, 0xbe, 0x2b, 0x73, 0xae,
                                0xf0, 0x85, 0x7d, 0x77, 0x81, 0x1f, 0x35, 0x2c, 0x07, 0x3b, 0x61,
                                0x08, 0xd7, 0x2d, 0x98, 0x10, 0xa3, 0x09, 0x14, 0xdf, 0xf4};
    const byte_t iv_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                               0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    const byte_t plaintext[] = {0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96,
                                0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a};
    const byte_t expected[] = {0xf5, 0x8c, 0x4c, 0x04, 0xd6, 0xe5, 0xf1, 0xba,
                               0x77, 0x9e, 0xab, 0xfb, 0x5f, 0x7b, 0xfb, 0xd6};

    auto encrypted = AES256::encrypt_cbc(const_byte_view{plaintext, 16}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 16});
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(encrypted[i], expected[i]);
    }
}

TEST_F(AES256Test, EncryptCbcTwoBlocksKnownVectorNist) {
    const byte_t key_bytes[] = {0x60, 0x3d, 0xeb, 0x10, 0x15, 0xca, 0x71, 0xbe, 0x2b, 0x73, 0xae,
                                0xf0, 0x85, 0x7d, 0x77, 0x81, 0x1f, 0x35, 0x2c, 0x07, 0x3b, 0x61,
                                0x08, 0xd7, 0x2d, 0x98, 0x10, 0xa3, 0x09, 0x14, 0xdf, 0xf4};
    const byte_t iv_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                               0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    const byte_t plaintext[] = {0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e,
                                0x11, 0x73, 0x93, 0x17, 0x2a, 0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03,
                                0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51};
    const byte_t expected[] = {0xf5, 0x8c, 0x4c, 0x04, 0xd6, 0xe5, 0xf1, 0xba, 0x77, 0x9e, 0xab,
                               0xfb, 0x5f, 0x7b, 0xfb, 0xd6, 0x9c, 0xfc, 0x4e, 0x96, 0x7e, 0xdb,
                               0x80, 0x8d, 0x67, 0x9f, 0x77, 0x7b, 0xc6, 0x70, 0x2c, 0x7d};

    auto encrypted = AES256::encrypt_cbc(const_byte_view{plaintext, 32}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 16});
    for (size_t i = 0; i < 32; ++i) {
        EXPECT_EQ(encrypted[i], expected[i]);
    }
}

TEST_F(AES256Test, EncryptEcbPkcs7LongStringRoundTrip) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    string_view original = "The quick brown fox jumps over the lazy dog. The quick brown fox jumps over the lazy dog. "
                           "The quick brown fox jumps over the lazy dog. The quick brown fox jumps over the lazy dog. "
                           "The quick brown fox jumps over the lazy dog. The quick brown fox jumps over the lazy dog.";

    auto encrypted = AES256::encrypt_ecb_hex(original, key_hex);
    auto decrypted = AES256::decrypt_ecb_hex(encrypted.view(), key_hex);
    EXPECT_EQ(decrypted, original);
}

TEST_F(AES256Test, EncryptCbcPkcs7LongStringRoundTrip) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    string_view iv_hex = "101112131415161718191a1b1c1d1e1f";
    string_view original = "The quick brown fox jumps over the lazy dog. The quick brown fox jumps over the lazy dog. "
                           "The quick brown fox jumps over the lazy dog. The quick brown fox jumps over the lazy dog. "
                           "The quick brown fox jumps over the lazy dog. The quick brown fox jumps over the lazy dog.";

    byte_vector key_bytes;
    for (size_t i = 0; i + 2 <= key_hex.size(); i += 2) {
        auto hex_val = hexadecimal::parse(key_hex.substr(i, 2));
        key_bytes.push_back(static_cast<byte_t>(hex_val.value()));
    }
    byte_vector iv_bytes;
    for (size_t i = 0; i + 2 <= iv_hex.size(); i += 2) {
        auto hex_val = hexadecimal::parse(iv_hex.substr(i, 2));
        iv_bytes.push_back(static_cast<byte_t>(hex_val.value()));
    }

    const_byte_view data{reinterpret_cast<const byte_t*>(original.data()), original.size()};
    auto encrypted = AES256::encrypt_cbc_pkcs7(data, key_bytes.view(), iv_bytes.view());
    auto decrypted = AES256::decrypt_cbc_pkcs7(encrypted.view(), key_bytes.view(), iv_bytes.view());
    string decrypted_str{reinterpret_cast<const char*>(decrypted.data()), decrypted.size()};
    EXPECT_EQ(decrypted_str, original);
}

TEST_F(AES256Test, EncryptEcbPkcs7AllPaddingSizes) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

    for (size_t len = 0; len <= 32; ++len) {
        string original(len, static_cast<char>('A' + len % 26));
        auto encrypted = AES256::encrypt_ecb_hex(original.view(), key_hex);
        auto decrypted = AES256::decrypt_ecb_hex(encrypted.view(), key_hex);
        EXPECT_EQ(decrypted, original) << "Failed for length " << len;
    }
}

TEST_F(AES256Test, EncryptCbcPkcs7AllPaddingSizes) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    string_view iv_hex = "101112131415161718191a1b1c1d1e1f";

    byte_vector key_bytes;
    for (size_t i = 0; i + 2 <= key_hex.size(); i += 2) {
        auto hex_val = hexadecimal::parse(key_hex.substr(i, 2));
        key_bytes.push_back(static_cast<byte_t>(hex_val.value()));
    }
    byte_vector iv_bytes;
    for (size_t i = 0; i + 2 <= iv_hex.size(); i += 2) {
        auto hex_val = hexadecimal::parse(iv_hex.substr(i, 2));
        iv_bytes.push_back(static_cast<byte_t>(hex_val.value()));
    }

    for (size_t len = 0; len <= 32; ++len) {
        string original(len, static_cast<char>('A' + len % 26));
        const_byte_view data{reinterpret_cast<const byte_t*>(original.data()), original.size()};
        auto encrypted = AES256::encrypt_cbc_pkcs7(data, key_bytes.view(), iv_bytes.view());
        auto decrypted = AES256::decrypt_cbc_pkcs7(encrypted.view(), key_bytes.view(), iv_bytes.view());
        string decrypted_str{reinterpret_cast<const char*>(decrypted.data()), decrypted.size()};
        EXPECT_EQ(decrypted_str, original) << "Failed for length " << len;
    }
}

TEST_F(AES256Test, EncryptEcbHexInvalidKeyLength) {
    string_view short_key = "0001020304050607";
    EXPECT_THROW(AES256::encrypt_ecb_hex("test", short_key), value_exception);
    EXPECT_THROW(AES256::encrypt_ecb_hex("test", ""), value_exception);
}

TEST_F(AES256Test, EncryptEcbHexNonHexCharacters) {
    string_view invalid_key = "gg0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    EXPECT_THROW(AES256::encrypt_ecb_hex("test", invalid_key), value_exception);
}

TEST_F(AES256Test, EncryptGcmKnownVectorWithLongAad) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t plaintext[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f};
    byte_t aad[255];
    for (size_t i = 0; i < 255; ++i) {
        aad[i] = static_cast<byte_t>(i);
    }
    const byte_t expected_ciphertext[] = {0x9a, 0x5f, 0xca, 0x1c, 0x03};
    const byte_t expected_tag[] = {0xf2, 0x76, 0x09, 0x78, 0xe7, 0x7d, 0x58, 0x7c,
                                   0x92, 0xfa, 0x7e, 0xaf, 0xeb, 0x5c, 0x1d, 0x49};

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(const_byte_view{plaintext, 5}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, const_byte_view{aad, 255}, tag, 16);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
}

TEST_F(AES256Test, EncryptGcmExactBlockBoundary) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    byte_t plaintext[16];
    for (size_t i = 0; i < 16; ++i) {
        plaintext[i] = static_cast<byte_t>(i);
    }
    const byte_t expected_ciphertext[] = {0xd2, 0x3b, 0xa4, 0x73, 0x68, 0x9d, 0x1c, 0x09,
                                          0x12, 0x75, 0x48, 0xc5, 0xcd, 0x15, 0xfa, 0xf6};
    const byte_t expected_tag[] = {0x22, 0xbe, 0x22, 0x44, 0x8f, 0x3a, 0xd7, 0x84,
                                   0x31, 0x1b, 0x0f, 0x54, 0xd0, 0xd9, 0x5e, 0xf6};

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(const_byte_view{plaintext, 16}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, {}, tag, 16);
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(encrypted[i], expected_ciphertext[i]);
    }
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(tag[i], expected_tag[i]);
    }
}

TEST_F(AES256Test, DecryptGcmExactBlockBoundary) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    const byte_t ciphertext[] = {0xd2, 0x3b, 0xa4, 0x73, 0x68, 0x9d, 0x1c, 0x09,
                                 0x12, 0x75, 0x48, 0xc5, 0xcd, 0x15, 0xfa, 0xf6};
    const byte_t tag[] = {0x22, 0xbe, 0x22, 0x44, 0x8f, 0x3a, 0xd7, 0x84,
                          0x31, 0x1b, 0x0f, 0x54, 0xd0, 0xd9, 0x5e, 0xf6};
    byte_t expected_plaintext[16];
    for (size_t i = 0; i < 16; ++i) {
        expected_plaintext[i] = static_cast<byte_t>(i);
    }

    auto decrypted = AES256::decrypt_gcm(const_byte_view{ciphertext, 16}, const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, {}, const_byte_view{tag, 16}, 16);
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(decrypted[i], expected_plaintext[i]);
    }
}

TEST_F(AES256Test, EncryptDecryptGcmMultiBlockRoundTrip) {
    const byte_t key_bytes[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
    const byte_t iv_bytes[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b};
    byte_vector aad(23);
    byte_vector plaintext(4096 + 7);
    for (size_t i = 0; i < aad.size(); ++i) {
        aad[i] = static_cast<byte_t>(i * 3);
    }
    for (size_t i = 0; i < plaintext.size(); ++i) {
        plaintext[i] = static_cast<byte_t>(i * 7 + 11);
    }

    byte_t tag[16];
    auto encrypted = AES256::encrypt_gcm(plaintext.view(), const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, aad.view(), tag, 16);
    EXPECT_EQ(encrypted.size(), plaintext.size());
    auto decrypted = AES256::decrypt_gcm(encrypted.view(), const_byte_view{key_bytes, 32},
                                         const_byte_view{iv_bytes, 12}, aad.view(), const_byte_view{tag, 16}, 16);
    EXPECT_EQ(decrypted.size(), plaintext.size());
    for (size_t i = 0; i < plaintext.size(); ++i) {
        EXPECT_EQ(decrypted[i], plaintext[i]);
    }
}

TEST_F(AES256Test, ConvenienceAes256EncryptDecryptRoundTrip) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    string_view original = "Test convenience functions";

    auto encrypted = aes256_encrypt(original, key_hex);
    auto decrypted = aes256_decrypt(encrypted.view(), key_hex);
    EXPECT_EQ(decrypted, original);
}

TEST_F(AES256Test, MultipleEncryptDecryptOperationsConsistent) {
    string_view key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    string_view original = "Consistency test string";

    auto encrypted1 = aes256_encrypt(original, key_hex);
    auto encrypted2 = aes256_encrypt(original, key_hex);
    auto decrypted1 = aes256_decrypt(encrypted1.view(), key_hex);
    auto decrypted2 = aes256_decrypt(encrypted2.view(), key_hex);

    EXPECT_EQ(encrypted1, encrypted2);
    EXPECT_EQ(decrypted1, original);
    EXPECT_EQ(decrypted2, original);
}

TEST_F(AES256Test, EncryptGcmRejectsOverLimitData) {
    if (sizeof(size_t) < 8) {
        GTEST_SKIP() << "the test requires a 64-bit size_t";
    }
    const byte_vector key(32, 0x01);
    const byte_vector iv(12, 0x02);
    byte_vector tag(16);
    byte_t dummy = 0;
    const const_byte_view huge(&dummy, static_cast<size_t>((static_cast<uint64_t>(1) << 36) - 31));
    EXPECT_THROW(static_cast<void>(
                         AES256::encrypt_gcm(huge, key.view(), iv.view(), const_byte_view(), tag.data(), tag.size())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(
                         AES256::decrypt_gcm(huge, key.view(), iv.view(), const_byte_view(), tag.view(), tag.size())),
                 value_exception);
}


TEST_F(AES256Test, GcmContextRoundTripAndInvocationAccounting) {
    const byte_vector key(32, 0x11);
    const byte_vector iv(12, 0x22);
    AES256_gcm_context context(key.view(), iv.view(), 3);
    EXPECT_EQ(context.invocations(), 0u);
    EXPECT_EQ(context.max_invocations(), 3u);

    const byte_vector plaintext{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17};
    const byte_vector aad{9, 8, 7};
    byte_vector tag(16);
    const byte_vector ciphertext = context.encrypt(plaintext.view(), aad.view(), tag.data(), tag.size());
    EXPECT_EQ(context.invocations(), 1u);
    const byte_vector decrypted = context.decrypt(ciphertext.view(), aad.view(), tag.view(), tag.size());
    EXPECT_EQ(context.invocations(), 2u);
    EXPECT_EQ(to_hex(decrypted), to_hex(plaintext));

    const byte_vector ciphertext2 = context.encrypt(plaintext.view(), aad.view(), tag.data(), tag.size());
    EXPECT_EQ(context.invocations(), 3u);
    EXPECT_THROW(static_cast<void>(context.decrypt(ciphertext2.view(), aad.view(), tag.view(), tag.size())),
                 value_exception);
    EXPECT_EQ(context.invocations(), 3u);
}

TEST_F(AES256Test, GcmContextCountsFailedAuthentication) {
    const byte_vector key(32, 0x33);
    const byte_vector iv(12, 0x44);
    AES256_gcm_context context(key.view(), iv.view(), 1);
    const byte_vector plaintext{1, 2, 3};
    const byte_vector aad{4, 5};
    byte_vector tag(16);
    const byte_vector ciphertext = context.encrypt(plaintext.view(), aad.view(), tag.data(), tag.size());
    EXPECT_EQ(context.invocations(), 1u);
    EXPECT_THROW(static_cast<void>(context.decrypt(ciphertext.view(), aad.view(), tag.view(), tag.size())),
                 value_exception);
    EXPECT_EQ(context.invocations(), 1u);
}

TEST_F(AES256Test, GcmContextRejectsInvalidParameters) {
    const byte_vector short_key(16, 0x01);
    const byte_vector key(32, 0x01);
    const byte_vector empty_iv;
    const byte_vector iv(12, 0x02);
    EXPECT_THROW(static_cast<void>(AES256_gcm_context(short_key.view(), iv.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256_gcm_context(key.view(), empty_iv.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256_gcm_context(key.view(), iv.view(), 0)), value_exception);
    const AES256_gcm_context context(key.view(), iv.view());
    EXPECT_EQ(context.max_invocations(), AES256_gcm_context::default_max_invocations());
}

TEST_F(AES256Test, RejectsInvalidBlockCipherParameters) {
    const byte_vector data(16, 0xAA);
    const byte_vector short_key(16, 0x01);
    const byte_vector bad_data(15, 0xAA);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_ecb(data.view(), short_key.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_ecb(data.view(), short_key.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_ecb(bad_data.view(), key_32.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_ecb(bad_data.view(), key_32.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_cbc(data.view(), short_key.view(), iv_16.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_cbc(data.view(), short_key.view(), iv_16.view())), value_exception);
    const byte_vector bad_iv(15, 0x02);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_cbc(data.view(), key_32.view(), bad_iv.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_cbc(data.view(), key_32.view(), bad_iv.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_cbc(bad_data.view(), key_32.view(), iv_16.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_cbc(bad_data.view(), key_32.view(), iv_16.view())), value_exception);
    EXPECT_THROW(AES256::decrypt_ecb_hex("00", string_view("00")), value_exception);
}

TEST_F(AES256Test, RejectsInvalidPkcs7Padding) {
    const byte_vector block_zero(16, 0x00);
    const byte_vector block_too_large(16, 0x11);
    const byte_vector block_mismatch = [] {
        byte_vector block(16, 0x02);
        block[14] = 0x01;
        return block;
    }();
    const byte_vector block_mismatch2 = [] {
        byte_vector block(16, 0x03);
        block[13] = 0x02;
        return block;
    }();
    const byte_vector cipher_zero = AES256::encrypt_ecb(block_zero.view(), key_32.view());
    const byte_vector cipher_large = AES256::encrypt_ecb(block_too_large.view(), key_32.view());
    const byte_vector cipher_mismatch = AES256::encrypt_ecb(block_mismatch.view(), key_32.view());
    const byte_vector cipher_mismatch2 = AES256::encrypt_ecb(block_mismatch2.view(), key_32.view());
    EXPECT_THROW(static_cast<void>(AES256::decrypt_ecb_pkcs7(cipher_zero.view(), key_32.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_ecb_pkcs7(cipher_large.view(), key_32.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_ecb_pkcs7(cipher_mismatch.view(), key_32.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_ecb_pkcs7(cipher_mismatch2.view(), key_32.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_cbc_pkcs7(cipher_zero.view(), key_32.view(), iv_16.view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_cbc_pkcs7(cipher_large.view(), key_32.view(), iv_16.view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_ecb_pkcs7(const_byte_view{}, key_32.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_cbc_pkcs7(const_byte_view{}, key_32.view(), iv_16.view())),
                 value_exception);
}

TEST_F(AES256Test, RejectsInvalidGcmParametersAndContextLifecycle) {
    const byte_vector data(4, 0x55);
    const byte_vector short_key(16, 0x01);
    const byte_vector empty_iv;
    byte_t tag[16]{};
    EXPECT_THROW(static_cast<void>(AES256::encrypt_gcm(data.view(), short_key.view(), iv_12.view(), const_byte_view(),
                                                       tag, sizeof(tag))),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_gcm(data.view(), key_32.view(), empty_iv.view(), const_byte_view(),
                                                       tag, sizeof(tag))),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_gcm(data.view(), key_32.view(), iv_12.view(), const_byte_view(),
                                                       nullptr, sizeof(tag))),
                 value_exception);
    EXPECT_THROW(static_cast<void>(
                         AES256::encrypt_gcm(data.view(), key_32.view(), iv_12.view(), const_byte_view(), tag, 11)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(
                         AES256::encrypt_gcm(data.view(), key_32.view(), iv_12.view(), const_byte_view(), tag, 17)),
                 value_exception);
    const byte_vector tag_bytes(16, 0x00);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_gcm(data.view(), short_key.view(), iv_12.view(), const_byte_view(),
                                                       tag_bytes.view(), 16)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_gcm(data.view(), key_32.view(), empty_iv.view(), const_byte_view(),
                                                       tag_bytes.view(), 16)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_gcm(data.view(), key_32.view(), iv_12.view(), const_byte_view(),
                                                       tag_bytes.view(), 11)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_gcm(data.view(), key_32.view(), iv_12.view(), const_byte_view(),
                                                       const_byte_view(tag_bytes.data(), 4), 16)),
                 value_exception);

    AES256_gcm_context original(key_32.view(), iv_12.view(), 2);
    AES256_gcm_context moved(move(original));
    EXPECT_THROW(static_cast<void>(original.encrypt(data.view(), const_byte_view(), tag, 16)), value_exception);
    EXPECT_THROW(static_cast<void>(original.decrypt(data.view(), const_byte_view(), tag_bytes.view(), 16)),
                 value_exception);
    const byte_vector ciphertext = moved.encrypt(data.view(), const_byte_view(), tag, 16);
    EXPECT_EQ(moved.invocations(), 1u);
    AES256_gcm_context target(key_32.view(), iv_12.view(), 5);
    target = move(moved);
    EXPECT_EQ(target.invocations(), 1u);
    EXPECT_EQ(target.max_invocations(), 2u);
    const byte_vector plaintext = target.decrypt(ciphertext.view(), const_byte_view(), const_byte_view(tag, 16), 16);
    EXPECT_EQ(to_hex(plaintext), to_hex(data));
}

TEST_F(AES256Test, GcmContextMoveAssignmentHandlesSelfAndEmpty) {
    const byte_vector data(16, 0x5a);
    byte_t tag[16];
    AES256_gcm_context context(key_32.view(), iv_12.view(), 3);
    AES256_gcm_context& self = context;
    context = move(self);
    EXPECT_EQ(context.max_invocations(), 3u);
    EXPECT_NO_THROW(static_cast<void>(context.encrypt(data.view(), const_byte_view(), tag, 16)));

    AES256_gcm_context source(key_32.view(), iv_12.view(), 1);
    AES256_gcm_context moved_source(move(source));
    EXPECT_EQ(moved_source.max_invocations(), 1u);
    AES256_gcm_context target(key_32.view(), iv_12.view(), 7);
    target = move(source);
    EXPECT_EQ(target.max_invocations(), 0u);
    EXPECT_THROW(static_cast<void>(target.encrypt(data.view(), const_byte_view(), tag, 16)), value_exception);

    AES256_gcm_context replacement(key_32.view(), iv_12.view(), 5);
    target = move(replacement);
    EXPECT_EQ(target.max_invocations(), 5u);
}
