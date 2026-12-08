#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector read_file(const char* relative) {
        const char* prefixes[] = {"", "../../", "../../../"};
        for (const char* prefix: prefixes) {
            const string candidate = string(prefix) + relative;
            file input;
            if (!input.open(path(candidate), false, file_access::read)) {
                continue;
            }
            const string content = input.read_binary();
            return byte_vector(reinterpret_cast<const byte_t*>(content.data()), content.size());
        }
        return {};
    }
    byte_t nib(char c) { return byte_t(c <= '9' ? c - '0' : (c | 32) - 'a' + 10); }
    byte_vector from_hex(const char* hex) {
        byte_vector out;
        size_t n = 0;
        while (hex[n] != '\0') {
            ++n;
        }
        for (size_t i = 0; i + 1 < n; i += 2) {
            out.push_back(byte_t((nib(hex[i]) << 4) | nib(hex[i + 1])));
        }
        return out;
    }
    byte_vector length_bytes(size_t length) {
        byte_vector out;
        if (length < 0x80) {
            out.push_back(byte_t(length));
            return out;
        }
        byte_t reversed[4];
        size_t count = 0;
        while (length != 0) {
            reversed[count++] = byte_t(length & 0xFF);
            length >>= 8;
        }
        out.push_back(byte_t(0x80 | count));
        for (size_t i = count; i > 0; --i) {
            out.push_back(reversed[i - 1]);
        }
        return out;
    }
    byte_vector tlv(byte_t tag, const byte_vector& content) {
        byte_vector out;
        out.push_back(tag);
        const byte_vector length = length_bytes(content.size());
        for (byte_t b: length) {
            out.push_back(b);
        }
        for (byte_t b: content) {
            out.push_back(b);
        }
        return out;
    }
    byte_vector concat(const vector<byte_vector>& parts) {
        byte_vector out;
        for (const auto& part: parts) {
            for (byte_t b: part) {
                out.push_back(b);
            }
        }
        return out;
    }
    byte_vector oid_p256() { return from_hex("2a8648ce3d030107"); }
    byte_vector oid_ec_public_key() { return from_hex("2a8648ce3d0201"); }
    byte_vector oid_ed25519() { return from_hex("2b6570"); }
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
    byte_vector der = from_hex("3003020101");
    EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
}
