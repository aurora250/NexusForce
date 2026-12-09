#include <NeForce/core/crypto/digest.hpp>
#include <NeForce/core/crypto/signature.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
