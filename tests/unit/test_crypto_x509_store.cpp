#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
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

TEST(X509StoreTest, VerifiesTrustedSelfSignedCertificate) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP() << "tests/resource/test-server.crt not found";
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    x509_store store;
    store.add_certificate(*certificate);
    EXPECT_EQ(store.size(), 1u);
    const vector<x509_cert> chain{certificate.value()};
    EXPECT_TRUE(store.verify(chain, string_view("localhost")));
    EXPECT_TRUE(store.verify(chain, string_view()));
    const x509_verify_result mismatch = store.verify(chain, string_view("example.com"));
    EXPECT_EQ(mismatch.error, x509_verify_error::hostname_mismatch);
    EXPECT_FALSE(mismatch);
}

TEST(X509StoreTest, ReportsUntrustedRoot) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP();
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    x509_store empty;
    const vector<x509_cert> chain{certificate.value()};
    const x509_verify_result result = empty.verify(chain, string_view("localhost"));
    EXPECT_EQ(result.error, x509_verify_error::untrusted_root);
    EXPECT_FALSE(result);
}

TEST(X509StoreTest, RejectsEmptyChain) {
    x509_store store;
    const x509_verify_result result = store.verify(vector<x509_cert>(), string_view());
    EXPECT_EQ(result.error, x509_verify_error::invalid_chain);
}

TEST(X509StoreTest, LoadsPemFile) {
    x509_store store;
    if (!store.load_file(path{"tests/resource/test-server.crt"})) {
        GTEST_SKIP() << "fixture not found";
    }
    EXPECT_EQ(store.size(), 1u);
}
