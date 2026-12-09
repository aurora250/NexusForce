#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/file/file.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector read_file(const string_view relative) {
        static const path prefixes[] = {path{""}, path{"../.."}, path{"../../.."}};
        for (const path& prefix: prefixes) {
            path candidate = prefix / relative;
            file input;
            if (!input.open(move(candidate), false, file_access::read)) {
                continue;
            }
            const string content = input.read_binary();
            return byte_vector(reinterpret_cast<const byte_t*>(content.data()), content.size());
        }
        return {};
    }
} // namespace


TEST(X509Test, ParsesRepositoryCertificate) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP() << "tests/resource/test-server.crt not found";
    }
    const string_view text(reinterpret_cast<const char*>(pem.data()), pem.size());
    const optional<pem_block> block = pem_decode(text);
    ASSERT_TRUE(block.has_value());
    const optional<x509_cert> certificate = x509_cert::parse(const_byte_view(block->der.data(), block->der.size()));
    ASSERT_TRUE(certificate.has_value());
    EXPECT_EQ(certificate->version(), 3u);
    EXPECT_EQ(certificate->subject().to_string(), string_view("CN=localhost"));
    EXPECT_EQ(certificate->issuer().to_string(), string_view("CN=localhost"));
    EXPECT_FALSE(certificate->serial_number().empty());
    EXPECT_TRUE(certificate->is_ca());
    EXPECT_TRUE(certificate->is_self_signed());
    EXPECT_TRUE(certificate->subject_public_key().is_valid());
    ASSERT_EQ(certificate->dns_names().size(), 1u);
    EXPECT_EQ(certificate->dns_names()[0], string_view("localhost"));
    ASSERT_EQ(certificate->ip_addresses().size(), 1u);
    EXPECT_EQ(certificate->ip_addresses()[0], string_view("127.0.0.1"));
    EXPECT_TRUE(certificate->verify_signature(*certificate));
}

TEST(X509Test, TimeValidityIsOrdered) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP();
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    EXPECT_LT(certificate->not_before(), certificate->not_after());
}

TEST(X509Test, PemRoundTrip) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP();
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    const string encoded = certificate->pem();
    EXPECT_NE(encoded.find("BEGIN CERTIFICATE"), string::npos);
    const optional<x509_cert> again = x509_cert::parse_pem(encoded.view());
    ASSERT_TRUE(again.has_value());
    EXPECT_EQ(to_hex(again->der()), to_hex(certificate->der()));
}

TEST(X509Test, RejectsMalformedData) {
    EXPECT_FALSE(x509_cert::parse(const_byte_view()).has_value());
    EXPECT_FALSE(x509_cert::parse_pem(string_view("garbage")).has_value());
    byte_vector der = from_hex("3003020101").value();
    EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
}
