#include <NeForce/core/crypto/digest.hpp>
#include <NeForce/core/crypto/signature.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/kdf/hkdf.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
#include <NeForce/core/string/string_view.hpp>
using namespace neforce;

namespace {
    byte_vector bytes_of(const char* text) {
        return byte_vector(reinterpret_cast<const byte_t*>(text), string_length(text));
    }
    byte_vector from_hex(const char* hex) {
        size_t length = 0;
        while (hex[length] != '\0') {
            ++length;
        }
        byte_vector out;
        for (size_t i = 0; i + 1 < length; i += 2) {
            auto digit = [](char c) -> unsigned {
                return c <= '9' ? unsigned(c - '0') : unsigned((c | 32) - 'a' + 10);
            };
            out.push_back(byte_t((digit(hex[i]) << 4) | digit(hex[i + 1])));
        }
        return out;
    }
} // namespace


TEST(Sha384Test, EmptyInput) {
    EXPECT_EQ(to_hex(SHA384::hash(const_byte_view())),
              "38b060a751ac96384cd9327eb1b1e36a21fdb71114be07434c0cc7bf63f6e1da274edebfe76f65fbd51ad2f14898b95b");
    EXPECT_EQ(SHA384::hash(const_byte_view()).size(), 48u);
}

TEST(Sha384Test, AbcVector) {
    EXPECT_EQ(SHA384::hash_hex(bytes_of("abc").view()),
              "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7");
}

TEST(Sha384Test, LongVector) {
    const string_view text = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrl"
                             "mnopqrsmnopqrstnopqrstu";
    const byte_vector data(reinterpret_cast<const byte_t*>(text.data()), text.size());
    EXPECT_EQ(SHA384::hash_hex(data.view()),
              "09330c33f71147e83d192fc782cd1b4753111b173b3b05d22fa08086e3b0f712fcc7c71a557e2db966c3e9fa91746039");
}

TEST(CryptoMetaTest, DigestMetadata) {
    EXPECT_EQ(digest_size(digest_algorithm::sha256), 32u);
    EXPECT_EQ(digest_size(digest_algorithm::sha384), 48u);
    EXPECT_EQ(digest_size(digest_algorithm::sha512), 64u);
    EXPECT_EQ(digest_name(digest_algorithm::sha384), string_view("sha384"));
}

TEST(CryptoMetaTest, SignatureMetadata) {
    const signature_traits pss = signature_algorithm_traits(signature_algorithm::rsa_pss_rsae_sha384);
    EXPECT_TRUE(pss.requires_pss);
    EXPECT_EQ(pss.digest, digest_algorithm::sha384);
    const signature_traits ecdsa = signature_algorithm_traits(signature_algorithm::ecdsa_secp256r1_sha256);
    EXPECT_TRUE(ecdsa.is_ecdsa);
    EXPECT_FALSE(ecdsa.requires_pss);
    EXPECT_EQ(signature_algorithm_name(signature_algorithm::ed25519), string_view("ed25519"));
    ASSERT_TRUE(signature_algorithm_from_name("RSA_PSS_RSAE_SHA256").has_value());
    EXPECT_EQ(*signature_algorithm_from_name("rsa_pss_rsae_sha256"), signature_algorithm::rsa_pss_rsae_sha256);
    EXPECT_FALSE(signature_algorithm_from_name("nope").has_value());
}

TEST(HkdfSha384Test, Rfc5869StyleVector) {
    const byte_vector ikm = from_hex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");
    const byte_vector salt = from_hex("000102030405060708090a0b0c");
    const byte_vector info = from_hex("f0f1f2f3f4f5f6f7f8f9");
    EXPECT_EQ(to_hex(HKDF_SHA384::extract(salt.view(), ikm.view())),
              "704b39990779ce1dc548052c7dc39f303570dd13fb39f7acc564680bef80e8dec70ee9a7e1f3e293ef68eceb072a5ade");
    EXPECT_EQ(to_hex(HKDF_SHA384::derive(ikm.view(), salt.view(), info.view(), 42)),
              "9b5097a86038b805309076a44b3a9f38063e25b516dcbf369f394cfab43685f748b6457763e4f0204fc5");
    EXPECT_EQ(to_hex(hkdf_sha384(ikm.view(), salt.view(), info.view(), 42)),
              "9b5097a86038b805309076a44b3a9f38063e25b516dcbf369f394cfab43685f748b6457763e4f0204fc5");
}

TEST(HkdfSha384Test, TooLongThrows) {
    EXPECT_THROW(HKDF_SHA384::expand(const_byte_view(), const_byte_view(), 255 * 48 + 1), value_exception);
}
