#include <NeForce/network/ssl/tls/tls_types.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(TlsTypesTest, CipherTraitsCoverSupportedSuites) {
    const tls_cipher_traits aes128 = cipher_traits(tls_cipher_suite::tls_aes_128_gcm_sha256);
    EXPECT_EQ(aes128.version, tls_version::tls_1_3);
    EXPECT_TRUE(aes128.forward_secret);
    EXPECT_EQ(aes128.key_length, 16u);
    EXPECT_EQ(aes128.iv_length, 12u);
    EXPECT_EQ(aes128.tag_length, 16u);

    const tls_cipher_traits aes256 = cipher_traits(tls_cipher_suite::tls_aes_256_gcm_sha384);
    EXPECT_EQ(aes256.version, tls_version::tls_1_3);
    EXPECT_EQ(aes256.key_length, 32u);

    const tls_cipher_traits tls12 = cipher_traits(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    EXPECT_EQ(tls12.version, tls_version::tls_1_2);
    EXPECT_TRUE(tls12.forward_secret);
    EXPECT_EQ(tls12.key_length, 16u);
    EXPECT_EQ(tls12.tag_length, 16u);

    const tls_cipher_traits unknown = cipher_traits(static_cast<tls_cipher_suite>(0xFFFF));
    EXPECT_EQ(unknown.key_length, 0u);
    EXPECT_EQ(unknown.iv_length, 0u);
    EXPECT_EQ(unknown.tag_length, 0u);
    EXPECT_FALSE(unknown.forward_secret);
}

TEST(TlsTypesTest, CipherSuiteNamesRoundTrip) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384,
                                       tls_cipher_suite::tls_chacha20_poly1305_sha256,
                                       tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384,
                                       tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384,
                                       tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256,
                                       tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256};
    for (const tls_cipher_suite suite: suites) {
        const optional<tls_cipher_suite> parsed = cipher_suite_from_name(cipher_suite_name(suite));
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(*parsed, suite);
    }
    EXPECT_EQ(cipher_suite_name(tls_cipher_suite::tls_aes_128_gcm_sha256), string_view("TLS_AES_128_GCM_SHA256"));
    EXPECT_EQ(cipher_suite_name(static_cast<tls_cipher_suite>(0xFFFF)), string_view("UNKNOWN"));
    EXPECT_FALSE(cipher_suite_from_name("TLS_UNKNOWN").has_value());
    EXPECT_FALSE(cipher_suite_from_name("").has_value());
}

TEST(TlsTypesTest, CipherSuiteNameIsCaseInsensitive) {
    const optional<tls_cipher_suite> lower = cipher_suite_from_name("tls_aes_128_gcm_sha256");
    ASSERT_TRUE(lower.has_value());
    EXPECT_EQ(*lower, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const optional<tls_cipher_suite> mixed = cipher_suite_from_name("Tls_Ecdhe_Rsa_With_Aes_128_Gcm_Sha256");
    ASSERT_TRUE(mixed.has_value());
    EXPECT_EQ(*mixed, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
}

TEST(TlsTypesTest, VersionNamesAndUnknownValues) {
    EXPECT_EQ(tls_version_name(tls_version::tls_1_2), string_view("TLSv1.2"));
    EXPECT_EQ(tls_version_name(tls_version::tls_1_3), string_view("TLSv1.3"));
    EXPECT_EQ(tls_version_name(static_cast<tls_version>(0x0301)), string_view("UNKNOWN"));
}

TEST(TlsTypesTest, WireValuesMatchIanaRegistry) {
    EXPECT_EQ(static_cast<uint16_t>(tls_version::tls_1_2), 0x0303);
    EXPECT_EQ(static_cast<uint16_t>(tls_version::tls_1_3), 0x0304);
    EXPECT_EQ(static_cast<uint8_t>(tls_content_type::handshake), 22);
    EXPECT_EQ(static_cast<uint8_t>(tls_content_type::application_data), 23);
    EXPECT_EQ(static_cast<uint8_t>(tls_alert::close_notify), 0);
    EXPECT_EQ(static_cast<uint8_t>(tls_alert::no_application_protocol), 120);
    EXPECT_EQ(static_cast<uint16_t>(tls_cipher_suite::tls_aes_128_gcm_sha256), 0x1301);
    EXPECT_EQ(static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256), 0xC02B);
}
