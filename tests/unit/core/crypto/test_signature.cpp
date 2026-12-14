#include <NeForce/core/crypto/signature.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SignatureMetadataTest, KnownNamesRoundTripIgnoringAsciiCase) {
    using algorithm = signature_algorithm;
    for (const auto candidate: {algorithm::rsa_pkcs1_sha256, algorithm::rsa_pkcs1_sha384, algorithm::rsa_pkcs1_sha512,
                                algorithm::ecdsa_secp256r1_sha256, algorithm::ecdsa_secp384r1_sha384,
                                algorithm::ecdsa_secp521r1_sha512, algorithm::rsa_pss_rsae_sha256,
                                algorithm::rsa_pss_rsae_sha384, algorithm::rsa_pss_rsae_sha512, algorithm::ed25519}) {
        const auto name = signature_algorithm_name(candidate);
        ASSERT_NE(name, "unknown");
        const auto found = signature_algorithm_from_name(name);
        ASSERT_TRUE(found);
        EXPECT_EQ(*found, candidate);
    }
    const auto upper = signature_algorithm_from_name("RSA_PSS_RSAE_SHA512");
    ASSERT_TRUE(upper);
    EXPECT_EQ(*upper, algorithm::rsa_pss_rsae_sha512);
}

TEST(SignatureMetadataTest, UnknownAndFamilyFlagsHaveDefinedDefaults) {
    using algorithm = signature_algorithm;
    const auto pss = signature_algorithm_traits(algorithm::rsa_pss_rsae_sha512);
    EXPECT_EQ(pss.digest, digest_algorithm::sha512);
    EXPECT_TRUE(pss.requires_pss);
    EXPECT_FALSE(pss.is_ecdsa);
    const auto ecdsa = signature_algorithm_traits(algorithm::ecdsa_secp384r1_sha384);
    EXPECT_EQ(ecdsa.digest, digest_algorithm::sha384);
    EXPECT_FALSE(ecdsa.requires_pss);
    EXPECT_TRUE(ecdsa.is_ecdsa);
    EXPECT_TRUE(signature_algorithm_traits(algorithm::ed25519).is_eddsa);
    EXPECT_FALSE(signature_algorithm_from_name(""));
    EXPECT_FALSE(signature_algorithm_from_name("ed25519-extra"));
    const auto unknown = static_cast<algorithm>(0xFFFF);
    EXPECT_EQ(signature_algorithm_name(unknown), "unknown");
    const auto traits = signature_algorithm_traits(unknown);
    EXPECT_EQ(traits.digest, digest_algorithm::sha256);
    EXPECT_FALSE(traits.requires_pss || traits.is_ecdsa || traits.is_eddsa);
}
