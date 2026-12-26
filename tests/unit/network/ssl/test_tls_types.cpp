#include "../../../../src/network/ssl/dtls_io.hpp"
#include "../../../../src/network/ssl/ssl_internal.hpp"
#include <NeForce/network/ssl/ssl_exception.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::inner;

namespace {
    optional<private_key> load_private_key(const string& relative) {
        const byte_vector pem = read_file(relative.view());
        if (pem.empty()) {
            return none;
        }
        return private_key::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    }

    optional<x509_cert> load_x509_pem(const string& relative) {
        const byte_vector pem = read_file(relative.view());
        if (pem.empty()) {
            return none;
        }
        return x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    }
} // namespace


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

TEST(TlsInternalTest, SniHostnameValidationCoversLabelAndIpRules) {
    EXPECT_TRUE(is_valid_sni_hostname("localhost"));
    EXPECT_TRUE(is_valid_sni_hostname("example.com."));
    EXPECT_TRUE(is_valid_sni_hostname("a.b.c.d"));
    EXPECT_TRUE(is_valid_sni_hostname("a-b.c-d"));
    EXPECT_TRUE(is_valid_sni_hostname("1.2.3"));
    EXPECT_TRUE(is_valid_sni_hostname("123.example"));
    EXPECT_FALSE(is_valid_sni_hostname(""));
    EXPECT_FALSE(is_valid_sni_hostname("."));
    EXPECT_FALSE(is_valid_sni_hostname("a..b"));
    EXPECT_FALSE(is_valid_sni_hostname("-a.b"));
    EXPECT_FALSE(is_valid_sni_hostname("a-.b"));
    EXPECT_FALSE(is_valid_sni_hostname("a-.b."));
    EXPECT_FALSE(is_valid_sni_hostname("bad host"));
    EXPECT_FALSE(is_valid_sni_hostname("a_b.c"));
    const string long_label = string(64, 'a') + ".b";
    const string long_host = string(256, 'a');
    EXPECT_FALSE(is_valid_sni_hostname(long_label.view()));
    EXPECT_FALSE(is_valid_sni_hostname(long_host.view()));
    EXPECT_FALSE(is_valid_sni_hostname("127.0.0.1"));
}

TEST(TlsInternalTest, SniHostnameAcceptsMaximumLengthAndBoundaryCharacters) {
    const string label(63, 'a');
    const string max_host = label + "." + label + "." + label + "." + label;
    ASSERT_EQ(max_host.size(), 255u);
    EXPECT_TRUE(is_valid_sni_hostname(max_host.view()));
    EXPECT_TRUE(is_valid_sni_hostname("z.example"));
    EXPECT_TRUE(is_valid_sni_hostname("A.example"));
    EXPECT_TRUE(is_valid_sni_hostname("Z.example"));
    const string too_long = max_host + "a";
    EXPECT_FALSE(is_valid_sni_hostname(too_long.view()));
}

TEST(TlsInternalTest, SniServerNameListParsingCoversMalformedEntries) {
    string host;
    bool present = true;
    EXPECT_FALSE(parse_sni_server_name_list(const_byte_view(), host, present));
    EXPECT_FALSE(present);
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0x00}.view(), host, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0x00, 0x00}.view(), host, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0x00, 0x01, 0x00}.view(), host, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0x00, 0x04, 0x00, 0x00, 0x05, 'a'}.view(), host, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0x00, 0x03, 0x00, 0x00, 0x00}.view(), host, present));
    EXPECT_FALSE(parse_sni_server_name_list(
            byte_vector{0x00, 0x08, 0x00, 0x00, 0x01, 'a', 0x00, 0x00, 0x01, 'a'}.view(), host, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0x00, 0x05, 0x00, 0x00, 0x02, '-', 'a'}.view(), host, present));

    present = false;
    EXPECT_TRUE(parse_sni_server_name_list(byte_vector{0x00, 0x04, 0x01, 0x00, 0x01, 'x'}.view(), host, present));
    EXPECT_FALSE(present);

    host.clear();
    EXPECT_TRUE(parse_sni_server_name_list(byte_vector{0x00, 0x04, 0x00, 0x00, 0x01, 'a'}.view(), host, present));
    EXPECT_TRUE(present);
    EXPECT_EQ(host, "a");

    host.clear();
    EXPECT_TRUE(parse_sni_server_name_list(
            byte_vector{0x00, 0x0E, 0x01, 0x00, 0x01, 'x', 0x00, 0x00, 0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e'}.view(),
            host, present));
    EXPECT_TRUE(present);
    EXPECT_EQ(host, "example");
}

TEST(TlsInternalTest, AlpnSelectionAndCertificateAuthoritiesValidation) {
    string selected = "existing";
    EXPECT_FALSE(parse_alpn_selection(const_byte_view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0x00, 0x02}.view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0x00, 0x01, 0x00}.view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0x00, 0x03, 0x02, 'h'}.view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0x00, 0x03, 0x00, 'h', '2'}.view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0x00, 0x03, 0x01, 'h', 'x'}.view(), selected));
    EXPECT_TRUE(parse_alpn_selection(byte_vector{0x00, 0x03, 0x02, 'h', '2'}.view(), selected));
    EXPECT_EQ(selected, "h2");

    EXPECT_FALSE(validate_certificate_authorities(const_byte_view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0x00}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0x00, 0x02}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0x00, 0x04, 0x00, 0x01, 'a'}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0x00, 0x04, 0x00, 0x01, 'A', 0x00}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0x00, 0x03, 0x00, 0x00, 0x00}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0x00, 0x04, 0x00, 0x05, 'A', 'B'}.view()));
    EXPECT_TRUE(validate_certificate_authorities(byte_vector{0x00, 0x03, 0x00, 0x01, 'A'}.view()));
    EXPECT_TRUE(validate_certificate_authorities(byte_vector{0x00, 0x06, 0x00, 0x01, 'A', 0x00, 0x01, 'B'}.view()));
}

TEST(TlsInternalTest, OidFiltersValidationCoversLengthAndTailErrors) {
    EXPECT_FALSE(validate_oid_filters(const_byte_view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0x00}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0x00, 0x03, 0x01, 0x2b}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0x00, 0x02, 0x00, 0x00}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0x00, 0x03, 0x03, 0x06, 0x01}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0x00, 0x03, 0x02, 0x06, 0x01}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0x00, 0x04, 0x01, 0x06, 0x00, 0x05}.view()));
    EXPECT_TRUE(validate_oid_filters(byte_vector{0x00, 0x04, 0x01, 0x2b, 0x00, 0x00}.view()));
    EXPECT_TRUE(validate_oid_filters(byte_vector{0x00, 0x06, 0x01, 0x2b, 0x00, 0x02, 0xAA, 0xBB}.view()));
}

TEST(TlsInternalTest, DowngradeSentinelExtensionLookupAndValidators) {
    byte_vector short_random(7, 0x11);
    apply_tls12_downgrade_sentinel(short_random);
    EXPECT_EQ(short_random, byte_vector(7, 0x11));
    EXPECT_FALSE(has_tls12_downgrade_sentinel(short_random.view()));
    byte_vector random(16, 0x11);
    apply_tls12_downgrade_sentinel(random);
    EXPECT_TRUE(has_tls12_downgrade_sentinel(random.view()));
    random[15] = static_cast<byte_t>(random[15] ^ 0x01U);
    EXPECT_FALSE(has_tls12_downgrade_sentinel(random.view()));

    const_byte_view value{};
    const byte_vector block{0x00, 0x2B, 0x00, 0x02, 0x01, 0x02, 0x00, 0x33, 0x00, 0x01, 0xAA};
    EXPECT_TRUE(find_extension(block.view(), 0x002B, value));
    ASSERT_EQ(value.size(), 2u);
    EXPECT_EQ(value[0], 0x01);
    EXPECT_EQ(value[1], 0x02);
    EXPECT_TRUE(find_extension(block.view(), 0x0033, value));
    ASSERT_EQ(value.size(), 1u);
    EXPECT_EQ(value[0], 0xAA);
    EXPECT_FALSE(find_extension(block.view(), 0x0100, value));
    EXPECT_FALSE(find_extension(byte_vector{0x00}.view(), 0x0000, value));
    EXPECT_FALSE(find_extension(byte_vector{0x00, 0x2B}.view(), 0x002B, value));
    EXPECT_FALSE(find_extension(byte_vector{0x00, 0x2B, 0x00, 0x05, 0x01}.view(), 0x002B, value));
    EXPECT_TRUE(has_extension(block.view(), 0x002B));
    EXPECT_FALSE(has_extension(block.view(), 0x9999));

    const byte_vector payload{0x02, 0x03, 0x04};
    const byte_vector extension = make_extension(0x002B, payload.view());
    const byte_vector same = make_extension(0x002B, payload);
    EXPECT_EQ(extension, same);
    EXPECT_EQ(extension.size(), 7u);

    EXPECT_TRUE(padding_extension_is_valid(const_byte_view()));
    EXPECT_TRUE(padding_extension_is_valid(byte_vector{0x00, 0x00, 0x00}.view()));
    EXPECT_FALSE(padding_extension_is_valid(byte_vector{0x00, 0x01}.view()));
    EXPECT_FALSE(padding_extension_is_valid(byte_vector{0x01}.view()));

    EXPECT_FALSE(ec_point_formats_allow_uncompressed(const_byte_view()));
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(byte_vector{0x01}.view()));
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(byte_vector{0x00, 0x00}.view()));
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(byte_vector{0x01, 0x01, 0x00}.view()));
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(byte_vector{0x01, 0x01}.view()));
    EXPECT_TRUE(ec_point_formats_allow_uncompressed(byte_vector{0x01, 0x00}.view()));
    EXPECT_TRUE(ec_point_formats_allow_uncompressed(byte_vector{0x02, 0x01, 0x00}.view()));
}

TEST(TlsInternalTest, DowngradeSentinelHandlesExactEightByteRandom) {
    byte_vector random(8, 0x11);
    apply_tls12_downgrade_sentinel(random);
    const byte_vector expected(tls12_downgrade_sentinel, tls12_downgrade_sentinel + sizeof(tls12_downgrade_sentinel));
    EXPECT_EQ(random, expected);
    EXPECT_TRUE(has_tls12_downgrade_sentinel(random.view()));
    random[0] = static_cast<byte_t>(random[0] ^ 0x01U);
    EXPECT_FALSE(has_tls12_downgrade_sentinel(random.view()));
}

TEST(TlsInternalTest, SuiteHelpersAndSignatureCodeMapping) {
    EXPECT_TRUE(is_dtls_suite(tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256));
    EXPECT_TRUE(is_dtls_suite(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
    EXPECT_TRUE(is_dtls_suite(tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384));
    EXPECT_TRUE(is_dtls_suite(tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384));
    EXPECT_FALSE(is_dtls_suite(tls_cipher_suite::tls_aes_128_gcm_sha256));
    EXPECT_FALSE(is_dtls_suite(tls_cipher_suite::tls_chacha20_poly1305_sha256));
    EXPECT_TRUE(contains_suite(vector<tls_cipher_suite>{tls_cipher_suite::tls_aes_128_gcm_sha256},
                               tls_cipher_suite::tls_aes_128_gcm_sha256));
    EXPECT_FALSE(contains_suite(vector<tls_cipher_suite>{tls_cipher_suite::tls_aes_128_gcm_sha256},
                                tls_cipher_suite::tls_aes_256_gcm_sha384));
    EXPECT_FALSE(contains_suite(vector<tls_cipher_suite>(), tls_cipher_suite::tls_aes_128_gcm_sha256));
    EXPECT_EQ(hash_for_suite(tls_cipher_suite::tls_aes_256_gcm_sha384), tls_hash::sha384);
    EXPECT_EQ(hash_for_suite(tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384), tls_hash::sha384);
    EXPECT_EQ(hash_for_suite(tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384), tls_hash::sha384);
    EXPECT_EQ(hash_for_suite(tls_cipher_suite::tls_chacha20_poly1305_sha256), tls_hash::sha256);
    EXPECT_EQ(hash_for_suite(tls_cipher_suite::tls_aes_128_gcm_sha256), tls_hash::sha256);

    const optional<signature_algorithm> rsa256 = signature_from_code(0x0401);
    ASSERT_TRUE(rsa256.has_value());
    EXPECT_EQ(*rsa256, signature_algorithm::rsa_pkcs1_sha256);
    const optional<signature_algorithm> rsa384 = signature_from_code(0x0501);
    ASSERT_TRUE(rsa384.has_value());
    EXPECT_EQ(*rsa384, signature_algorithm::rsa_pkcs1_sha384);
    const optional<signature_algorithm> rsa512 = signature_from_code(0x0601);
    ASSERT_TRUE(rsa512.has_value());
    EXPECT_EQ(*rsa512, signature_algorithm::rsa_pkcs1_sha512);
    const optional<signature_algorithm> ec256 = signature_from_code(0x0403);
    ASSERT_TRUE(ec256.has_value());
    EXPECT_EQ(*ec256, signature_algorithm::ecdsa_secp256r1_sha256);
    const optional<signature_algorithm> ec384 = signature_from_code(0x0503);
    ASSERT_TRUE(ec384.has_value());
    EXPECT_EQ(*ec384, signature_algorithm::ecdsa_secp384r1_sha384);
    const optional<signature_algorithm> ec521 = signature_from_code(0x0603);
    ASSERT_TRUE(ec521.has_value());
    EXPECT_EQ(*ec521, signature_algorithm::ecdsa_secp521r1_sha512);
    const optional<signature_algorithm> pss256 = signature_from_code(0x0804);
    ASSERT_TRUE(pss256.has_value());
    EXPECT_EQ(*pss256, signature_algorithm::rsa_pss_rsae_sha256);
    const optional<signature_algorithm> pss384 = signature_from_code(0x0805);
    ASSERT_TRUE(pss384.has_value());
    EXPECT_EQ(*pss384, signature_algorithm::rsa_pss_rsae_sha384);
    const optional<signature_algorithm> pss512 = signature_from_code(0x0806);
    ASSERT_TRUE(pss512.has_value());
    EXPECT_EQ(*pss512, signature_algorithm::rsa_pss_rsae_sha512);
    const optional<signature_algorithm> ed = signature_from_code(0x0807);
    ASSERT_TRUE(ed.has_value());
    EXPECT_EQ(*ed, signature_algorithm::ed25519);
    EXPECT_FALSE(signature_from_code(0x0000).has_value());
    EXPECT_FALSE(signature_from_code(0x0402).has_value());
}

TEST(TlsInternalTest, SignatureAlgorithmsExtensionParsing) {
    vector<uint16_t> schemes;
    schemes.push_back(0x9999);
    EXPECT_FALSE(parse_signature_algorithms_extension(const_byte_view(), schemes));
    EXPECT_TRUE(schemes.empty());
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0x00}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0x00, 0x00}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0x00, 0x01, 0x04}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0x00, 0x04, 0x04, 0x01}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0x00, 0x04, 0x04, 0x01, 0x04, 0x01}.view(), schemes));
    EXPECT_TRUE(parse_signature_algorithms_extension(byte_vector{0x00, 0x04, 0x04, 0x01, 0x08, 0x07}.view(), schemes));
    ASSERT_EQ(schemes.size(), 2u);
    EXPECT_EQ(schemes[0], 0x0401);
    EXPECT_EQ(schemes[1], 0x0807);
}

TEST(TlsInternalTest, SignatureSchemeMatchingCoversRsaEcAndEd25519) {
    const optional<private_key> rsa = load_private_key("tests/resource/test-server.key");
    const optional<private_key> ec256 = load_private_key("tests/resource/crypto/ecc-dtls/server-ec.key");
    const optional<private_key> ec384 = load_private_key("tests/resource/crypto/ecc-dtls/server-ec384.key");
    const optional<private_key> ed = load_private_key("tests/resource/vectors/key/ed25519_0_pkcs8.pem");
    ASSERT_TRUE(rsa.has_value());
    ASSERT_TRUE(ec256.has_value());
    ASSERT_TRUE(ec384.has_value());
    ASSERT_TRUE(ed.has_value());
    EXPECT_EQ(rsa->type(), public_key::algorithm::rsa);
    EXPECT_EQ(ec256->type(), public_key::algorithm::ec);
    EXPECT_EQ(ec384->type(), public_key::algorithm::ec);
    EXPECT_EQ(ed->type(), public_key::algorithm::ed25519);

    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0804, true));
    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0805, true));
    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0806, true));
    EXPECT_FALSE(signature_scheme_matches_key(*rsa, 0x0401, true));
    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0401, false));
    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0501, false));
    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0601, false));
    EXPECT_FALSE(signature_scheme_matches_key(*rsa, 0x0403, false));
    EXPECT_TRUE(signature_scheme_matches_key(*ec256, 0x0403, true));
    EXPECT_FALSE(signature_scheme_matches_key(*ec256, 0x0503, true));
    EXPECT_FALSE(signature_scheme_matches_key(*ec256, 0x0807, true));
    EXPECT_TRUE(signature_scheme_matches_key(*ec384, 0x0503, true));
    EXPECT_FALSE(signature_scheme_matches_key(*ec384, 0x0403, true));
    EXPECT_FALSE(signature_scheme_matches_key(*ec384, 0x0807, true));
    EXPECT_TRUE(signature_scheme_matches_key(*ed, 0x0807, true));
    EXPECT_FALSE(signature_scheme_matches_key(*ed, 0x0403, true));

    EXPECT_EQ(preferred_signature_code(*rsa), 0x0804);
    EXPECT_EQ(preferred_signature_code(*ec256), 0x0403);
    EXPECT_EQ(preferred_signature_code(*ec384), 0x0503);
    EXPECT_EQ(preferred_signature_code(*ed), 0x0807);
    EXPECT_EQ(preferred_tls12_signature_code(*rsa), 0x0401);
    EXPECT_EQ(preferred_tls12_signature_code(*ec256), 0x0403);
    EXPECT_EQ(preferred_tls12_signature_code(*ec384), 0x0503);
    EXPECT_EQ(preferred_tls12_signature_code(*ed), 0x0807);
}

TEST(TlsInternalTest, CertificateChainSignatureSchemeChecks) {
    const optional<x509_cert> certificate = load_x509_pem("tests/resource/test-server.crt");
    ASSERT_TRUE(certificate.has_value());
    const optional<signature_algorithm> algorithm = certificate->certificate_signature_algorithm();
    ASSERT_TRUE(algorithm.has_value());
    const auto code = static_cast<uint16_t>(*algorithm);
    vector<x509_cert> chain;
    EXPECT_FALSE(certificate_chain_supports_signature_schemes(chain, vector<uint16_t>{code}));
    chain.push_back(*certificate);
    EXPECT_FALSE(certificate_chain_supports_signature_schemes(chain, vector<uint16_t>()));
    EXPECT_TRUE(certificate_chain_supports_signature_schemes(chain, vector<uint16_t>{code}));
    EXPECT_FALSE(certificate_chain_supports_signature_schemes(chain,
                                                              vector<uint16_t>{static_cast<uint16_t>(code ^ 0xFFFFU)}));
    chain.push_back(*certificate);
    EXPECT_TRUE(certificate_chain_supports_signature_schemes(chain, vector<uint16_t>{code}));
    EXPECT_TRUE(contains_signature_scheme(vector<uint16_t>{code, 0x1234}, code));
    EXPECT_FALSE(contains_signature_scheme(vector<uint16_t>{0x1234}, code));
    EXPECT_FALSE(contains_signature_scheme(vector<uint16_t>(), code));
}

TEST(TlsInternalTest, StatusRequestAndCertificateStatusEncoding) {
    bool requested = true;
    EXPECT_FALSE(parse_status_request_client_extension(const_byte_view(), requested));
    EXPECT_FALSE(requested);
    EXPECT_FALSE(parse_status_request_client_extension(byte_vector{0x01}.view(), requested));
    EXPECT_FALSE(parse_status_request_client_extension(byte_vector{0x01, 0x00, 0x02, 0xAA}.view(), requested));
    EXPECT_FALSE(parse_status_request_client_extension(byte_vector{0x01, 0x00, 0x00}.view(), requested));
    EXPECT_FALSE(
            parse_status_request_client_extension(byte_vector{0x01, 0x00, 0x00, 0x00, 0x00, 0xAA}.view(), requested));
    EXPECT_TRUE(parse_status_request_client_extension(byte_vector{0x01, 0x00, 0x00, 0x00, 0x00}.view(), requested));
    EXPECT_TRUE(requested);
    EXPECT_TRUE(parse_status_request_client_extension(byte_vector{0x02, 0x00, 0x00, 0x00, 0x00}.view(), requested));
    EXPECT_FALSE(requested);
    const_byte_view response{};
    EXPECT_FALSE(parse_certificate_status(const_byte_view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{0x02, 0x00, 0x00, 0x01, 0xAA}.view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{0x01, 0x00, 0x00, 0x00}.view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{0x01, 0x00, 0x00, 0x05, 0xAA}.view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{0x01, 0x00, 0x00, 0x01, 0xAA, 0xBB}.view(), response));
    const byte_vector body = make_certificate_status_body(byte_vector{0xAA, 0xBB, 0xCC}.view());
    ASSERT_TRUE(parse_certificate_status(body.view(), response));
    ASSERT_EQ(response.size(), 3u);
    EXPECT_EQ(response[0], 0xAA);
    EXPECT_EQ(response[2], 0xCC);
}

TEST(TlsInternalTest, CertificateVerifyContentFormat) {
    const byte_vector hash(32, 0x5A);
    const byte_vector content = make_certificate_verify_content("server", hash.view());
    ASSERT_EQ(content.size(), 64u + 9u + 6u + 18u + 1u + 32u);
    for (size_t index = 0; index < 64; ++index) {
        EXPECT_EQ(content[index], 0x20);
    }
    EXPECT_EQ(string_view(reinterpret_cast<const char*>(content.data() + 64), 9), "TLS 1.3, ");
    EXPECT_EQ(string_view(reinterpret_cast<const char*>(content.data() + 73), 6), "server");
    EXPECT_EQ(string_view(reinterpret_cast<const char*>(content.data() + 79), 18), " CertificateVerify");
    EXPECT_EQ(content[97], 0);
    EXPECT_EQ(content[98], 0x5A);
    EXPECT_EQ(content[129], 0x5A);
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST(TlsInternalTest, TransientDatagramErrorsMatchExpectedErrnos) {
    EXPECT_TRUE(is_transient_datagram_error(ECONNREFUSED));
    EXPECT_TRUE(is_transient_datagram_error(EINTR));
    EXPECT_TRUE(is_transient_datagram_error(EAGAIN));
    EXPECT_TRUE(is_transient_datagram_error(EWOULDBLOCK));
    EXPECT_TRUE(is_transient_datagram_error(EMSGSIZE));
    EXPECT_TRUE(is_transient_datagram_error(ENETUNREACH));
    EXPECT_TRUE(is_transient_datagram_error(EHOSTUNREACH));
    EXPECT_FALSE(is_transient_datagram_error(0));
    EXPECT_FALSE(is_transient_datagram_error(99999));
}
#endif
