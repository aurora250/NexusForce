#include <NeForce/network/ssl/ssl_exception.hpp>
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

TEST(TlsTypesTest, TlsErrorCategoryCoversEveryKnownError) {
    struct error_case {
        tls_errc error;
        const char* message;
    };
    const error_case cases[] = {{tls_errc::protocol_error, "TLS protocol error"},
                                {tls_errc::unexpected_message, "TLS unexpected handshake message"},
                                {tls_errc::decode_error, "TLS decode error"},
                                {tls_errc::decrypt_error, "TLS decrypt error"},
                                {tls_errc::bad_record_mac, "TLS record authentication failed"},
                                {tls_errc::record_overflow, "TLS record overflow"},
                                {tls_errc::handshake_failure, "TLS handshake failure"},
                                {tls_errc::bad_certificate, "TLS bad certificate"},
                                {tls_errc::certificate_expired, "TLS certificate expired"},
                                {tls_errc::unknown_ca, "TLS unknown CA"},
                                {tls_errc::hostname_mismatch, "TLS hostname mismatch"},
                                {tls_errc::no_application_protocol, "TLS no application protocol"},
                                {tls_errc::unsupported_version, "TLS unsupported version"},
                                {tls_errc::unsupported_cipher, "TLS unsupported cipher suite"},
                                {tls_errc::unsupported_group, "TLS unsupported key exchange group"},
                                {tls_errc::would_block, "TLS operation would block"},
                                {tls_errc::closed, "TLS connection closed"}};
    for (const auto& item: cases) {
        EXPECT_EQ(tls_category().message(static_cast<int32_t>(item.error)), string(item.message));
    }
    EXPECT_EQ(tls_category().message(0), "Unknown TLS error");
    EXPECT_EQ(tls_category().message(9999), "Unknown TLS error");
}

TEST(TlsTypesTest, SslErrorCategoryDelegatesToTlsCategory) {
    EXPECT_STREQ(ssl_category().name(), "ssl");
    EXPECT_EQ(ssl_category().message(0), "");
    EXPECT_EQ(ssl_category().message(static_cast<int32_t>(tls_errc::decode_error)), "TLS decode error");
    EXPECT_EQ(ssl_category().message(static_cast<int32_t>(tls_errc::unknown_ca)), "TLS unknown CA");
}

TEST(TlsTypesTest, SslExceptionConstructorsCarryCodeAndType) {
    const ssl_exception by_default;
    EXPECT_STREQ(by_default.what(), "SSL Operation Failed.");
    EXPECT_STREQ(by_default.type(), "ssl_exception");
    EXPECT_EQ(by_default.code().value(), 0);
    EXPECT_EQ(&by_default.code().category(), &ssl_category());

    const ssl_exception by_code(static_cast<int>(tls_errc::bad_certificate));
    EXPECT_STREQ(by_code.what(), "TLS bad certificate");
    EXPECT_EQ(by_code.code().value(), static_cast<int>(tls_errc::bad_certificate));
    EXPECT_EQ(&by_code.code().category(), &ssl_category());

    const ssl_exception with_info("custom ssl failure", static_cast<int>(tls_errc::closed));
    EXPECT_STREQ(with_info.what(), "custom ssl failure");
    EXPECT_EQ(with_info.code().value(), static_cast<int>(tls_errc::closed));

    const value_exception source("wrapped");
    const ssl_exception wrapped(source);
    EXPECT_STREQ(wrapped.what(), "wrapped");
    EXPECT_STREQ(wrapped.type(), "ssl_exception");
}

TEST(TlsTypesTest, LastSslAndTlsErrorsAreEmptySslCodes) {
    const error_code ssl_error = ssl_exception::last_ssl_error();
    EXPECT_EQ(ssl_error.value(), 0);
    EXPECT_EQ(&ssl_error.category(), &ssl_category());
    const error_code tls_error = ssl_exception::last_tls_error();
    EXPECT_EQ(tls_error.value(), 0);
    EXPECT_EQ(&tls_error.category(), &ssl_category());
}
