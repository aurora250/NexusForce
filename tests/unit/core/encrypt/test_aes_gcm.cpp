#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector zeros(const size_t length) {
        byte_vector result;
        result.resize(length);
        return result;
    }

    byte_vector pattern(const size_t length, const byte_t seed) {
        byte_vector result;
        result.resize(length);
        for (size_t i = 0; i < length; ++i) {
            result[i] = static_cast<byte_t>(seed + (i * 37));
        }
        return result;
    }

    void expect_bytes(const byte_vector& actual, const byte_vector& expected) {
        ASSERT_EQ(actual.size(), expected.size());
        for (size_t i = 0; i < actual.size(); ++i) {
            EXPECT_EQ(actual[i], expected[i]) << "byte mismatch at index " << i;
        }
    }

    void expect_roundtrip(const aes_key_size size, const byte_vector& key, const size_t plaintext_length,
                          const size_t nonce_length, const size_t aad_length) {
        aes_gcm cipher(size, key.view());
        ASSERT_TRUE(cipher.is_valid());
        EXPECT_EQ(cipher.key_size(), key.size());

        const byte_vector plaintext = pattern(plaintext_length, 0x11);
        const byte_vector nonce = pattern(nonce_length, 0x5a);
        const byte_vector aad = pattern(aad_length, 0xa5);

        byte_vector tag(16);
        const byte_vector ciphertext =
                cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), tag.size());
        ASSERT_EQ(ciphertext.size(), plaintext.size());

        if (!plaintext.empty()) {
            bool different = false;
            for (size_t i = 0; i < plaintext.size(); ++i) {
                if (ciphertext[i] != plaintext[i]) {
                    different = true;
                    break;
                }
            }
            EXPECT_TRUE(different);
        }

        const byte_vector recovered = cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view());
        expect_bytes(recovered, plaintext);
    }
} // namespace


TEST(AesGcmNist, Aes128EmptyPlaintext) {
    const byte_vector key = zeros(16);
    const byte_vector nonce = zeros(12);
    const byte_vector empty;
    const byte_vector expected_tag = from_hex("58e2fccefa7e3061367f1d57a4e7455a").value();

    aes_gcm cipher(aes_key_size::bits_128, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(empty.view(), nonce.view(), empty.view(), tag.data(), 16);

    EXPECT_TRUE(ciphertext.empty());
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), empty.view(), tag.view()), empty);
}

TEST(AesGcmNist, Aes128SingleBlock) {
    const byte_vector key = zeros(16);
    const byte_vector nonce = zeros(12);
    const byte_vector empty;
    const byte_vector plaintext = zeros(16);
    const byte_vector expected_ciphertext = from_hex("0388dace60b6a392f328c2b971b2fe78").value();
    const byte_vector expected_tag = from_hex("ab6e47d42cec13bdf53a67b21257bddf").value();

    aes_gcm cipher(aes_key_size::bits_128, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), empty.view(), tag.data(), 16);

    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), empty.view(), tag.view()), plaintext);
}

TEST(AesGcmNist, Aes256EmptyPlaintext) {
    const byte_vector key = zeros(32);
    const byte_vector nonce = zeros(12);
    const byte_vector empty;
    const byte_vector expected_tag = from_hex("530f8afbc74536b9a963b4f1c4cb738b").value();

    aes_gcm cipher(aes_key_size::bits_256, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(empty.view(), nonce.view(), empty.view(), tag.data(), 16);

    EXPECT_TRUE(ciphertext.empty());
    expect_bytes(tag, expected_tag);
}

TEST(AesGcmNist, Aes128MultiBlockWithAad) {
    const byte_vector key = from_hex("feffe9928665731c6d6a8f9467308308").value();
    const byte_vector nonce = from_hex("cafebabefacedbaddecaf888").value();
    const byte_vector aad = from_hex("feedfacedeadbeeffeedfacedeadbeefabaddad2").value();
    const byte_vector plaintext = from_hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                           "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39")
                                          .value();
    const byte_vector expected_ciphertext = from_hex("42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
                                                     "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091")
                                                    .value();
    const byte_vector expected_tag = from_hex("5bc94fbc3221a5db94fae95ae7121a47").value();

    aes_gcm cipher(aes_key_size::bits_128, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), plaintext);
}

TEST(AesGcmNist, Aes256MultiBlockWithAad) {
    const byte_vector key = from_hex("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308").value();
    const byte_vector nonce = from_hex("cafebabefacedbaddecaf888").value();
    const byte_vector aad = from_hex("feedfacedeadbeeffeedfacedeadbeefabaddad2").value();
    const byte_vector plaintext = from_hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                           "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39")
                                          .value();
    const byte_vector expected_ciphertext = from_hex("522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa"
                                                     "8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662")
                                                    .value();
    const byte_vector expected_tag = from_hex("76fc6ece0f4e1768cddf8853bb2d551b").value();

    aes_gcm cipher(aes_key_size::bits_256, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), plaintext);
}

TEST(AesGcmNist, Aes256NoAad64Byte) {
    // NIST Test Case 6: the reported ciphertext and tag belong to the 64-byte
    // no-AAD plaintext, not to the 60-byte AAD variant above.
    const byte_vector key = from_hex("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308").value();
    const byte_vector nonce = from_hex("cafebabefacedbaddecaf888").value();
    const byte_vector empty;
    const byte_vector plaintext = from_hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                           "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255")
                                          .value();
    const byte_vector expected_ciphertext = from_hex("522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa"
                                                     "8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662898015ad")
                                                    .value();
    const byte_vector expected_tag = from_hex("b094dac5d93471bdec1a502270e3cc6c").value();

    aes_gcm cipher(aes_key_size::bits_256, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), empty.view(), tag.data(), 16);

    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), empty.view(), tag.view()), plaintext);
}

TEST(AesGcmNist, Aes192MultiBlockWithAad) {
    const byte_vector key = from_hex("feffe9928665731c6d6a8f9467308308feffe9928665731c").value();
    const byte_vector nonce = from_hex("cafebabefacedbaddecaf888").value();
    const byte_vector aad = from_hex("feedfacedeadbeeffeedfacedeadbeefabaddad2").value();
    const byte_vector plaintext = from_hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                           "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39")
                                          .value();
    const byte_vector expected_ciphertext = from_hex("3980ca0b3c00e841eb06fac4872a2757859e1ceaa6efd984628593b40ca1e19c"
                                                     "7d773d00c144c525ac619d18c84a3f4718e2448b2fe324d9ccda2710")
                                                    .value();
    const byte_vector expected_tag = from_hex("2519498e80f1478f37ba55bd6d27618c").value();

    aes_gcm cipher(aes_key_size::bits_192, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), plaintext);
}

TEST(AesGcmNist, Aes128EightByteNonce) {
    const byte_vector key = from_hex("feffe9928665731c6d6a8f9467308308").value();
    const byte_vector nonce = from_hex("cafebabefacedbad").value();
    const byte_vector aad = from_hex("feedfacedeadbeeffeedfacedeadbeefabaddad2").value();
    const byte_vector plaintext = from_hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                           "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39")
                                          .value();
    const byte_vector expected_ciphertext = from_hex("61353b4c2806934a777ff51fa22a4755699b2a714fcdc6f83766e5f97b6c7423"
                                                     "73806900e49f24b22b097544d4896b424989b5e1ebac0f07c23f4598")
                                                    .value();
    const byte_vector expected_tag = from_hex("3612d2e79e3b0785561be14aaca2fccb").value();

    aes_gcm cipher(aes_key_size::bits_128, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), plaintext);
}

TEST(AesGcmNist, Aes192EightByteNonce) {
    const byte_vector key = from_hex("feffe9928665731c6d6a8f9467308308feffe9928665731c").value();
    const byte_vector nonce = from_hex("cafebabefacedbad").value();
    const byte_vector aad = from_hex("feedfacedeadbeeffeedfacedeadbeefabaddad2").value();
    const byte_vector plaintext = from_hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                           "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39")
                                          .value();
    const byte_vector expected_ciphertext = from_hex("0f10f599ae14a154ed24b36e25324db8c566632ef2bbb34f8347280fc4507057"
                                                     "fddc29df9a471f75c66541d4d4dad1c9e93a19a58e8b473fa0f062f7")
                                                    .value();
    const byte_vector expected_tag = from_hex("65dcc57fcf623a24094fcca40d3533f8").value();

    aes_gcm cipher(aes_key_size::bits_192, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), plaintext);
}

TEST(AesGcmNist, Aes256EightByteNonce) {
    const byte_vector key = from_hex("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308").value();
    const byte_vector nonce = from_hex("cafebabefacedbad").value();
    const byte_vector aad = from_hex("feedfacedeadbeeffeedfacedeadbeefabaddad2").value();
    const byte_vector plaintext = from_hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                           "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39")
                                          .value();
    const byte_vector expected_ciphertext = from_hex("c3762df1ca787d32ae47c13bf19844cbaf1ae14d0b976afac52ff7d79bba9de0"
                                                     "feb582d33934a4f0954cc2363bc73f7862ac430e64abe499f47c9b1f")
                                                    .value();
    const byte_vector expected_tag = from_hex("3a337dbf46a792c45e454913fe2ea8f2").value();

    aes_gcm cipher(aes_key_size::bits_256, key.view());
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), plaintext);
}

TEST(AesGcmRoundTrip, Aes128Variants) {
    const byte_vector key = pattern(16, 0x01);
    const size_t lengths[] = {0, 1, 16, 17, 63, 100};
    const size_t nonce_lengths[] = {12, 8, 17};
    const size_t aad_lengths[] = {0, 7};
    for (const size_t length: lengths) {
        for (const size_t nonce_length: nonce_lengths) {
            for (const size_t aad_length: aad_lengths) {
                expect_roundtrip(aes_key_size::bits_128, key, length, nonce_length, aad_length);
            }
        }
    }
}

TEST(AesGcmRoundTrip, Aes192Variants) {
    const byte_vector key = pattern(24, 0x02);
    const size_t lengths[] = {0, 1, 16, 17, 63, 100};
    const size_t nonce_lengths[] = {12, 8, 17};
    const size_t aad_lengths[] = {0, 7};
    for (const size_t length: lengths) {
        for (const size_t nonce_length: nonce_lengths) {
            for (const size_t aad_length: aad_lengths) {
                expect_roundtrip(aes_key_size::bits_192, key, length, nonce_length, aad_length);
            }
        }
    }
}

TEST(AesGcmRoundTrip, Aes256Variants) {
    const byte_vector key = pattern(32, 0x03);
    const size_t lengths[] = {0, 1, 16, 17, 63, 100};
    const size_t nonce_lengths[] = {12, 8, 17};
    const size_t aad_lengths[] = {0, 7};
    for (const size_t length: lengths) {
        for (const size_t nonce_length: nonce_lengths) {
            for (const size_t aad_length: aad_lengths) {
                expect_roundtrip(aes_key_size::bits_256, key, length, nonce_length, aad_length);
            }
        }
    }
}

TEST(AesGcmRoundTrip, LargePlaintext) {
    expect_roundtrip(aes_key_size::bits_128, pattern(16, 0x10), 1024, 12, 33);
    expect_roundtrip(aes_key_size::bits_192, pattern(24, 0x20), 4096, 12, 0);
    expect_roundtrip(aes_key_size::bits_256, pattern(32, 0x30), 1000, 16, 21);
}

TEST(AesGcmAuth, AadTamperRejected) {
    const byte_vector key = pattern(32, 0x44);
    const aes_gcm cipher(aes_key_size::bits_256, key.view());
    const byte_vector plaintext = pattern(50, 0x11);
    const byte_vector nonce = pattern(12, 0x22);
    const byte_vector aad = pattern(13, 0x33);
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    byte_vector tampered_aad = aad;
    tampered_aad[0] = static_cast<byte_t>(tampered_aad[0] ^ 0x01);
    EXPECT_THROW((void) cipher.decrypt(ciphertext.view(), nonce.view(), tampered_aad.view(), tag.view()),
                 value_exception);
    expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), plaintext);
}

TEST(AesGcmAuth, CiphertextTamperRejected) {
    const byte_vector key = pattern(16, 0x55);
    const aes_gcm cipher(aes_key_size::bits_128, key.view());
    const byte_vector plaintext = pattern(37, 0x66);
    const byte_vector nonce = pattern(12, 0x77);
    const byte_vector aad = pattern(9, 0x88);
    byte_vector tag(16);
    byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    ciphertext[3] = static_cast<byte_t>(ciphertext[3] ^ 0x80);
    EXPECT_THROW((void) cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), value_exception);
}

TEST(AesGcmAuth, TagTamperRejected) {
    const byte_vector key = pattern(24, 0x99);
    const aes_gcm cipher(aes_key_size::bits_192, key.view());
    const byte_vector plaintext = pattern(64, 0xaa);
    const byte_vector nonce = pattern(12, 0xbb);
    const byte_vector aad = pattern(0, 0x00);
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);

    byte_vector tampered_tag = tag;
    tampered_tag[15] = static_cast<byte_t>(tampered_tag[15] ^ 0x01);
    EXPECT_THROW((void) cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tampered_tag.view()),
                 value_exception);
}

TEST(AesGcmAuth, WrongKeyRejected) {
    const byte_vector plaintext = pattern(48, 0xcc);
    const byte_vector nonce = pattern(12, 0xdd);
    const byte_vector aad = pattern(4, 0xee);
    const byte_vector key = pattern(32, 0x01);
    const byte_vector other_key = pattern(32, 0x02);
    const aes_gcm encryptor(aes_key_size::bits_256, key.view());
    const aes_gcm decryptor(aes_key_size::bits_256, other_key.view());

    byte_vector tag(16);
    const byte_vector ciphertext = encryptor.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);
    EXPECT_THROW((void) decryptor.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), value_exception);
}

TEST(AesGcmAuth, TruncatedTagVerification) {
    const byte_vector key = pattern(16, 0x12);
    const aes_gcm cipher(aes_key_size::bits_128, key.view());
    const byte_vector plaintext = pattern(80, 0x34);
    const byte_vector nonce = pattern(12, 0x56);
    const byte_vector aad = pattern(11, 0x78);
    byte_vector full_tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), full_tag.data(), 16);

    for (size_t tag_length = 4; tag_length <= 16; ++tag_length) {
        byte_vector truncated;
        truncated.resize(tag_length);
        for (size_t i = 0; i < tag_length; ++i) {
            truncated[i] = full_tag[i];
        }
        expect_bytes(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), truncated.view()), plaintext);

        byte_vector generated;
        generated.resize(tag_length);
        const byte_vector generated_ciphertext =
                cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), generated.data(), tag_length);
        expect_bytes(generated_ciphertext, ciphertext);
        expect_bytes(generated, truncated);
    }
}

TEST(AesGcmValidation, EncryptRejectsEmptyNonce) {
    const byte_vector key = pattern(16, 0x01);
    const aes_gcm cipher(aes_key_size::bits_128, key.view());
    const byte_vector plaintext = pattern(16, 0x02);
    const byte_vector empty;
    byte_vector tag(16);
    EXPECT_THROW((void) cipher.encrypt(plaintext.view(), empty.view(), empty.view(), tag.data(), 16), value_exception);
}

TEST(AesGcmValidation, DecryptRejectsEmptyNonce) {
    const byte_vector key = pattern(16, 0x01);
    const aes_gcm cipher(aes_key_size::bits_128, key.view());
    const byte_vector plaintext = pattern(16, 0x02);
    const byte_vector nonce = pattern(12, 0x03);
    const byte_vector empty;
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), empty.view(), tag.data(), 16);
    EXPECT_THROW((void) cipher.decrypt(ciphertext.view(), empty.view(), empty.view(), tag.view()), value_exception);
}

TEST(AesGcmValidation, EncryptRejectsNullTag) {
    const byte_vector key = pattern(16, 0x01);
    const aes_gcm cipher(aes_key_size::bits_128, key.view());
    const byte_vector plaintext = pattern(16, 0x02);
    const byte_vector nonce = pattern(12, 0x03);
    const byte_vector empty;
    EXPECT_THROW((void) cipher.encrypt(plaintext.view(), nonce.view(), empty.view(), nullptr, 16), value_exception);
}

TEST(AesGcmValidation, EncryptRejectsInvalidTagLength) {
    const byte_vector key = pattern(16, 0x01);
    const aes_gcm cipher(aes_key_size::bits_128, key.view());
    const byte_vector plaintext = pattern(16, 0x02);
    const byte_vector nonce = pattern(12, 0x03);
    const byte_vector empty;
    byte_vector tag(20);
    EXPECT_THROW((void) cipher.encrypt(plaintext.view(), nonce.view(), empty.view(), tag.data(), 3), value_exception);
    EXPECT_THROW((void) cipher.encrypt(plaintext.view(), nonce.view(), empty.view(), tag.data(), 17), value_exception);
}

TEST(AesGcmValidation, DecryptRejectsInvalidTagLength) {
    const byte_vector key = pattern(16, 0x01);
    const aes_gcm cipher(aes_key_size::bits_128, key.view());
    const byte_vector plaintext = pattern(16, 0x02);
    const byte_vector nonce = pattern(12, 0x03);
    const byte_vector empty;
    byte_vector tag(16);
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), empty.view(), tag.data(), 16);

    EXPECT_THROW((void) cipher.decrypt(ciphertext.view(), nonce.view(), empty.view(), const_byte_view{tag.data(), 3}),
                 value_exception);
    const byte_vector long_tag = zeros(17);
    EXPECT_THROW((void) cipher.decrypt(ciphertext.view(), nonce.view(), empty.view(), long_tag.view()),
                 value_exception);
}

TEST(AesGcmValidation, ConstructorRejectsWrongKeyLength) {
    const byte_vector key_15 = zeros(15);
    const byte_vector key_16 = zeros(16);
    const byte_vector key_17 = zeros(17);
    const byte_vector key_23 = zeros(23);
    const byte_vector key_24 = zeros(24);
    const byte_vector key_31 = zeros(31);
    const byte_vector key_32 = zeros(32);
    const byte_vector empty;

    EXPECT_THROW(aes_gcm(aes_key_size::bits_128, key_15.view()), value_exception);
    EXPECT_THROW(aes_gcm(aes_key_size::bits_128, key_17.view()), value_exception);
    EXPECT_THROW(aes_gcm(aes_key_size::bits_128, empty.view()), value_exception);
    EXPECT_THROW(aes_gcm(aes_key_size::bits_192, key_16.view()), value_exception);
    EXPECT_THROW(aes_gcm(aes_key_size::bits_192, key_32.view()), value_exception);
    EXPECT_THROW(aes_gcm(aes_key_size::bits_256, key_23.view()), value_exception);
    EXPECT_THROW(aes_gcm(aes_key_size::bits_256, key_31.view()), value_exception);
    EXPECT_THROW(aes_gcm(static_cast<aes_key_size>(200), key_16.view()), value_exception);

    const aes_gcm cipher_128(aes_key_size::bits_128, key_16.view());
    const aes_gcm cipher_192(aes_key_size::bits_192, key_24.view());
    const aes_gcm cipher_256(aes_key_size::bits_256, key_32.view());
    EXPECT_TRUE(cipher_128.is_valid());
    EXPECT_TRUE(cipher_192.is_valid());
    EXPECT_TRUE(cipher_256.is_valid());
}

TEST(AesGcmValidation, DefaultConstructedIsInvalid) {
    const aes_gcm cipher;
    EXPECT_FALSE(cipher.is_valid());
    EXPECT_EQ(cipher.key_size(), 0u);

    const byte_vector plaintext = pattern(16, 0x01);
    const byte_vector nonce = pattern(12, 0x02);
    const byte_vector empty;
    byte_vector tag(16);
    EXPECT_THROW((void) cipher.encrypt(plaintext.view(), nonce.view(), empty.view(), tag.data(), 16), value_exception);
    EXPECT_THROW((void) cipher.decrypt(plaintext.view(), nonce.view(), empty.view(), tag.view()), value_exception);
}

TEST(AesGcmValidation, KeySizeReportsByteLength) {
    const byte_vector key_128 = pattern(16, 0x01);
    const byte_vector key_192 = pattern(24, 0x02);
    const byte_vector key_256 = pattern(32, 0x03);
    const aes_gcm cipher_128(aes_key_size::bits_128, key_128.view());
    const aes_gcm cipher_192(aes_key_size::bits_192, key_192.view());
    const aes_gcm cipher_256(aes_key_size::bits_256, key_256.view());
    EXPECT_EQ(cipher_128.key_size(), 16u);
    EXPECT_EQ(cipher_192.key_size(), 24u);
    EXPECT_EQ(cipher_256.key_size(), 32u);
}

TEST(AesGcmMove, MoveConstructorTransfersState) {
    const byte_vector key = pattern(24, 0x0a);
    const byte_vector plaintext = pattern(45, 0x0b);
    const byte_vector nonce = pattern(12, 0x0c);
    const byte_vector aad = pattern(6, 0x0d);
    aes_gcm original(aes_key_size::bits_192, key.view());

    byte_vector expected_tag(16);
    const byte_vector expected_ciphertext =
            original.encrypt(plaintext.view(), nonce.view(), aad.view(), expected_tag.data(), 16);

    aes_gcm moved(static_cast<aes_gcm&&>(original));
    EXPECT_TRUE(moved.is_valid());
    EXPECT_FALSE(original.is_valid());
    EXPECT_EQ(original.key_size(), 0u);
    EXPECT_EQ(moved.key_size(), 24u);

    byte_vector tag(16);
    const byte_vector ciphertext = moved.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);
    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
    expect_bytes(moved.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view()), plaintext);
}

TEST(AesGcmMove, MoveAssignmentTransfersState) {
    const byte_vector key = pattern(32, 0x1a);
    const byte_vector plaintext = pattern(29, 0x1b);
    const byte_vector nonce = pattern(8, 0x1c);
    const byte_vector aad = pattern(3, 0x1d);
    aes_gcm source(aes_key_size::bits_256, key.view());

    byte_vector expected_tag(16);
    const byte_vector expected_ciphertext =
            source.encrypt(plaintext.view(), nonce.view(), aad.view(), expected_tag.data(), 16);

    const byte_vector other_key = pattern(16, 0x1e);
    aes_gcm target(aes_key_size::bits_128, other_key.view());
    target = static_cast<aes_gcm&&>(source);
    EXPECT_TRUE(target.is_valid());
    EXPECT_FALSE(source.is_valid());
    EXPECT_EQ(source.key_size(), 0u);
    EXPECT_EQ(target.key_size(), 32u);

    byte_vector tag(16);
    const byte_vector ciphertext = target.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);
    expect_bytes(ciphertext, expected_ciphertext);
    expect_bytes(tag, expected_tag);
}

TEST(AesGcmMove, MovedFromObjectThrows) {
    const byte_vector key = pattern(16, 0x2a);
    aes_gcm original(aes_key_size::bits_128, key.view());
    aes_gcm moved(static_cast<aes_gcm&&>(original));
    const byte_vector plaintext = pattern(16, 0x2b);
    const byte_vector nonce = pattern(12, 0x2c);
    const byte_vector empty;
    byte_vector tag(16);

    EXPECT_THROW((void) original.encrypt(plaintext.view(), nonce.view(), empty.view(), tag.data(), 16),
                 value_exception);
    EXPECT_TRUE(moved.is_valid());
}

TEST(AesGcmValidation, RejectsPlaintextBeyondSp80038dLimit) {
    if (sizeof(size_t) < 8) {
        GTEST_SKIP() << "the test requires a 64-bit size_t";
    }
    const byte_vector key = pattern(16, 0x01);
    const byte_vector nonce = pattern(12, 0x02);
    aes_gcm cipher(aes_key_size::bits_128, key.view());
    byte_vector tag(16);
    byte_t dummy = 0;
    const const_byte_view huge(&dummy, static_cast<size_t>((static_cast<uint64_t>(1) << 36) - 31));
    EXPECT_THROW(static_cast<void>(cipher.encrypt(huge, nonce.view(), const_byte_view(), tag.data(), tag.size())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(cipher.decrypt(huge, nonce.view(), const_byte_view(), tag.view())), value_exception);
}

TEST(AesGcmValidation, RejectsInvalidKeySizeEnum) {
    const byte_vector key = pattern(16, 0x4a);
    EXPECT_THROW(static_cast<void>(aes_gcm(static_cast<aes_key_size>(99), key.view())), value_exception);
}

TEST(AesGcmMove, MovesFromEmptyAndHandlesSelfAssignment) {
    const byte_vector key = pattern(16, 0x4b);
    aes_gcm empty;
    aes_gcm moved_empty(static_cast<aes_gcm&&>(empty));
    EXPECT_FALSE(moved_empty.is_valid());

    aes_gcm original(aes_key_size::bits_128, key.view());
    aes_gcm& self = original;
    original = static_cast<aes_gcm&&>(self);
    EXPECT_TRUE(original.is_valid());
    EXPECT_EQ(original.key_size(), 16u);

    aes_gcm target(aes_key_size::bits_128, key.view());
    target = static_cast<aes_gcm&&>(moved_empty);
    EXPECT_FALSE(target.is_valid());
    EXPECT_EQ(target.key_size(), 0u);
}
