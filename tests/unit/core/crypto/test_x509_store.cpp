#include <NeForce/core/crypto/x509_store.hpp>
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
