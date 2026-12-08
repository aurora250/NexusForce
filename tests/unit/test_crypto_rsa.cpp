#include <NeForce/core/crypto/digest.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/string/string_view.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    const char* const message = "NeForce RSA test message";
    const char* const other_message = "NeForce RSA other message";

    const char* const public_spki_hex =
            "30820122300d06092a864886f70d01010105000382010f003082010a0282010100b4f344161e68f3989d79f235a70e0b"
            "f1dbdb67f6e47668e76347e2d27e629629183ddefde8ad6d460d758cfbbe2d6b5c7ad5c32b3d0a35401b55dfd0aac42a"
            "105d422bf7d9dd468f5e7a6f200ad164dfab6c356e910ab6cbef1288ade0f94cabeae192c92aa2870e2a8d6a82a42595"
            "e2c9e9968081e3a5ee7b9dad3898abbf5a86192199d1c1fa9294a2735fb433f46aa791bc812ef2463723213f621e78c0"
            "40cab9aaae472b9c818d33d772f80c68a531bffeebffa2d5cc5fda65117f84695f35947f1fa4833199d9b5dcd66a9c93"
            "469d3d46fe4eb75daf1903c441f58b513f537567e2a31363cf88b141d84f3c7d07d44d32066416ec6ea5e57b77813dca"
            "490203010001";

    const char* const public_pkcs1_hex =
            "3082010a0282010100b4f344161e68f3989d79f235a70e0bf1dbdb67f6e47668e76347e2d27e629629183ddefde8ad6d"
            "460d758cfbbe2d6b5c7ad5c32b3d0a35401b55dfd0aac42a105d422bf7d9dd468f5e7a6f200ad164dfab6c356e910ab6"
            "cbef1288ade0f94cabeae192c92aa2870e2a8d6a82a42595e2c9e9968081e3a5ee7b9dad3898abbf5a86192199d1c1fa"
            "9294a2735fb433f46aa791bc812ef2463723213f621e78c040cab9aaae472b9c818d33d772f80c68a531bffeebffa2d5"
            "cc5fda65117f84695f35947f1fa4833199d9b5dcd66a9c93469d3d46fe4eb75daf1903c441f58b513f537567e2a31363"
            "cf88b141d84f3c7d07d44d32066416ec6ea5e57b77813dca490203010001";

    const char* const private_pkcs8_hex =
            "308204bd020100300d06092a864886f70d0101010500048204a7308204a30201000282010100b4f344161e68f3989d79"
            "f235a70e0bf1dbdb67f6e47668e76347e2d27e629629183ddefde8ad6d460d758cfbbe2d6b5c7ad5c32b3d0a35401b55"
            "dfd0aac42a105d422bf7d9dd468f5e7a6f200ad164dfab6c356e910ab6cbef1288ade0f94cabeae192c92aa2870e2a8d"
            "6a82a42595e2c9e9968081e3a5ee7b9dad3898abbf5a86192199d1c1fa9294a2735fb433f46aa791bc812ef246372321"
            "3f621e78c040cab9aaae472b9c818d33d772f80c68a531bffeebffa2d5cc5fda65117f84695f35947f1fa4833199d9b5"
            "dcd66a9c93469d3d46fe4eb75daf1903c441f58b513f537567e2a31363cf88b141d84f3c7d07d44d32066416ec6ea5e5"
            "7b77813dca490203010001028201000891fd078f2929607114f583d505b54b1f3ea50dec842f33c660013e36fe345e7d"
            "e77048565ce07010f3205a4c079aae26a3393b3308e8bcc08eb0ab116b79128d5834fce834b2c2d796b4ecaf967b509c"
            "ade359f944a8a3c00f00aa3b9d9324115bddb7e96d0938828b701fffe647d315fd1a43bbe32c58bf42189235a8ecc728"
            "6c18b586a3bf24d127a18c8c7d6d7f99012a96c0f31ce2abe5efef99ea6ab850a06abab57f02a0bafda2892dec0a500a"
            "cc4f1c84e938b902a3158f3a395a78a6ef220a988f597a6b491f2de8b4b73cb67d1799cdd435adbb42712a883f107339"
            "cde64abb210c593e290fbc13be9865621373982ed22ea9042a2564d22ea20102818100df2296e5bf54645189ce575136"
            "d7e98d5eca83971eec77a913120a616433c5c8daf64eeebd7da2d1f7d6ba1e3fc3a94f24a347a02d4e7dd062b722a2f5"
            "63588c55c4a4c8f2760e24de125452c0fc9721f32edaa2f2094d02ad5cdf5ed48b4649d17989c4b3cc0c9a07dbd9a1c3"
            "a37b087dfa42e9fa21bb65623115782edda79d02818100cf9a13ce8477aaa943dd1fabaeae5a48f442f799ef89f1b4ed"
            "0a45b36107e5213a426bfc386216bcf9c98656006e56179bedb6916d913d6893e49018c8c2fcdd50a78666f9cef3256a"
            "312f85a6c4f0262be308d1ad56aedd2afa52a99c3ffc4132b73dbc2b021afa931e2872f59aa54c5446970f04d073695c"
            "841addb50f4b9d0281802594cfd1763e227f51347da462164f71ce0b51ca7c1cdbb29051b389dfb4909559bbae63ab6a"
            "a3a7b59466d87d68d8f549786eb1ddafa0a51e5b35ec3864391fb9ba5afeb54788ee50b0c99efe7e0c7e5d5500e1fcdd"
            "f02889466120b9af93710f64e6fd48430fc4499a8fb71d1a45b8926f3a21ea4d1020ed3ed31ce0d7d8490281806d92f6"
            "875755ce271f21b458aa8f6e29f97aeb333dc282682b80f37f1564d464705aa4a270a41d3a4b6139dd64c6d7fc081a34"
            "f5976e448a511d1f8d6551bda396b185780ebc538bd8fbf3084918c364725f97c50c07a7ae26c40f2364cc44f9a8aa1d"
            "149762ba18add40a277b48cf9c7512f9223d3944e144aa997f91d46be502818100b3f772c0346447dd4c31c462af216b"
            "596fef137fc0f0e29de0341ea81785998cabcae394e546db601e3f8041c5de9cda5723c56c5c6a7e05a4f76c5a5ccc58"
            "68e0414df9b408c17bacb4e3399d2a5154ce03c22b358ceda4d7c2606edb4aff37e128915b0dc0a2eb670bf6c3f5036a"
            "9b745d63e762b819fbebcabfedf8da01bd";

    const char* const private_pkcs1_hex =
            "308204a30201000282010100b4f344161e68f3989d79f235a70e0bf1dbdb67f6e47668e76347e2d27e629629183ddefd"
            "e8ad6d460d758cfbbe2d6b5c7ad5c32b3d0a35401b55dfd0aac42a105d422bf7d9dd468f5e7a6f200ad164dfab6c356e"
            "910ab6cbef1288ade0f94cabeae192c92aa2870e2a8d6a82a42595e2c9e9968081e3a5ee7b9dad3898abbf5a86192199"
            "d1c1fa9294a2735fb433f46aa791bc812ef2463723213f621e78c040cab9aaae472b9c818d33d772f80c68a531bffeeb"
            "ffa2d5cc5fda65117f84695f35947f1fa4833199d9b5dcd66a9c93469d3d46fe4eb75daf1903c441f58b513f537567e2"
            "a31363cf88b141d84f3c7d07d44d32066416ec6ea5e57b77813dca490203010001028201000891fd078f2929607114f5"
            "83d505b54b1f3ea50dec842f33c660013e36fe345e7de77048565ce07010f3205a4c079aae26a3393b3308e8bcc08eb0"
            "ab116b79128d5834fce834b2c2d796b4ecaf967b509cade359f944a8a3c00f00aa3b9d9324115bddb7e96d0938828b70"
            "1fffe647d315fd1a43bbe32c58bf42189235a8ecc7286c18b586a3bf24d127a18c8c7d6d7f99012a96c0f31ce2abe5ef"
            "ef99ea6ab850a06abab57f02a0bafda2892dec0a500acc4f1c84e938b902a3158f3a395a78a6ef220a988f597a6b491f"
            "2de8b4b73cb67d1799cdd435adbb42712a883f107339cde64abb210c593e290fbc13be9865621373982ed22ea9042a25"
            "64d22ea20102818100df2296e5bf54645189ce575136d7e98d5eca83971eec77a913120a616433c5c8daf64eeebd7da2"
            "d1f7d6ba1e3fc3a94f24a347a02d4e7dd062b722a2f563588c55c4a4c8f2760e24de125452c0fc9721f32edaa2f2094d"
            "02ad5cdf5ed48b4649d17989c4b3cc0c9a07dbd9a1c3a37b087dfa42e9fa21bb65623115782edda79d02818100cf9a13"
            "ce8477aaa943dd1fabaeae5a48f442f799ef89f1b4ed0a45b36107e5213a426bfc386216bcf9c98656006e56179bedb6"
            "916d913d6893e49018c8c2fcdd50a78666f9cef3256a312f85a6c4f0262be308d1ad56aedd2afa52a99c3ffc4132b73d"
            "bc2b021afa931e2872f59aa54c5446970f04d073695c841addb50f4b9d0281802594cfd1763e227f51347da462164f71"
            "ce0b51ca7c1cdbb29051b389dfb4909559bbae63ab6aa3a7b59466d87d68d8f549786eb1ddafa0a51e5b35ec3864391f"
            "b9ba5afeb54788ee50b0c99efe7e0c7e5d5500e1fcddf02889466120b9af93710f64e6fd48430fc4499a8fb71d1a45b8"
            "926f3a21ea4d1020ed3ed31ce0d7d8490281806d92f6875755ce271f21b458aa8f6e29f97aeb333dc282682b80f37f15"
            "64d464705aa4a270a41d3a4b6139dd64c6d7fc081a34f5976e448a511d1f8d6551bda396b185780ebc538bd8fbf30849"
            "18c364725f97c50c07a7ae26c40f2364cc44f9a8aa1d149762ba18add40a277b48cf9c7512f9223d3944e144aa997f91"
            "d46be502818100b3f772c0346447dd4c31c462af216b596fef137fc0f0e29de0341ea81785998cabcae394e546db601e"
            "3f8041c5de9cda5723c56c5c6a7e05a4f76c5a5ccc5868e0414df9b408c17bacb4e3399d2a5154ce03c22b358ceda4d7"
            "c2606edb4aff37e128915b0dc0a2eb670bf6c3f5036a9b745d63e762b819fbebcabfedf8da01bd";

    const char* const pkcs1_signature_hex =
            "18060413206fb4df84954f7ef5909d1d2c4be2dad2249e4c04688442c4443fc763a270973e0f30d7001c73828c48bf54"
            "52b98181bf137ae7668d162934f8b14b2fd4f57a60727431c768e444940f39e015ce1061ebf59108a630ec96d918f67b"
            "b4ed4304adeedf75e9265cfa20b19283d5aa59cb3fa02889288a84f83fc6a0a838a958c893af0777fc8a5d23f2ca0330"
            "ee82406f9616786cf21dcc347cd80f0685f35c23eb7a3691ea4c049e933609f7fb6cc62574cd0fa921fa63d4f8b67eff"
            "eda18c057908f3246a475eb0ca8c76492be46bc0a76b68a355392ecafbb182b8d7278a950a2ccd6bbc86620f61bf78c4"
            "131d9a27b42f986f7622cb1939fe918f";

    const char* const pss_signature_hex =
            "45719bc90dbab595fdacc3b5f022ac99affd4810627bedf891118e2d58c21ecd22514d3f51aa6d9678a3c8bd475e30ae"
            "74a8d4e8e9bc0d9b5bfe45aa749e49bc270fb710ce144bc37b734d7eb208b559d294c81548fbbfadb7e85bd3682b0788"
            "a610fd845dea807be4362805784a54378ad07f7322e125d07dca9ffe0a45120cccb261a16a3fdd94822901f10130b6fb"
            "2d800e9e8560efb457fcdca2fe072f4fab01a233528d2a519fe2a7ef3942924178fc4d1f5d8168355a4f01ec672623f8"
            "2804fb882270772f7a45496e93fa8a537aba8ae3efb8be1205b6b3f59702c146bc35cf9238f37595a9d2cf68689892b8"
            "c2d6272396569bcfe64ae6049d03aebc";

    const char* const digest_hex = "546aedf824658353dabbf6cb4533629c5b6cbbce2d3e3f3661bf655fbd6dc9b7";

    const char* const rsa1024_public_spki_hex =
            "30819f300d06092a864886f70d010101050003818d0030818902818100d760f2cde072978d1122a8fe82bbe5a888d144"
            "40121f8bd800f2e0f4be13ed95c2894cc6780e6862efdf658161ed3c9859c7c79ea6796c48786a9097c05cb52f092ae3"
            "52b9d470c5a18d609addf319a9b4fd744fa94e703bffeb8cdf079113f03566a12e99ef38f8afaa8eca48e4d69984bc5b"
            "3920583e1394d83820c6d25eab0203010001";

    const char* const rsa1024_private_pkcs8_hex =
            "30820275020100300d06092a864886f70d01010105000482025f3082025b02010002818100d760f2cde072978d1122a8"
            "fe82bbe5a888d14440121f8bd800f2e0f4be13ed95c2894cc6780e6862efdf658161ed3c9859c7c79ea6796c48786a90"
            "97c05cb52f092ae352b9d470c5a18d609addf319a9b4fd744fa94e703bffeb8cdf079113f03566a12e99ef38f8afaa8e"
            "ca48e4d69984bc5b3920583e1394d83820c6d25eab02030100010281802d0cae3cb9d1be3957783478e7c77d85fef826"
            "9a70300104314e9c17151afdfaf131dec9349b6ee222e24b4d00baaa8e0359723b90fe9cd39bbc4e7a2f5634df3b84b3"
            "374609a496da8fc28dbd87cf10b796e5eb1ff207a459fa0a0b4fb05eee42f2cdee6e1276c4a5e8acbd4ec98645e1ad0e"
            "06543133b5a94636dd22e3cb21024100ead74f743b9826b1c8c5816c315eab5acd0e5342fb2b7e5835cac8aea84a47a2"
            "06614f50d5c7c4528efcbf5c9956093e2aecafdb567373e8a9851e8df70c9d1f024100eac8bb7609af5ab9ff5a30a72a"
            "45c27c7fa8a871ca5a14f46aea15bcb3eb2a743efca3578754b56e635cb5d7fe76ba8b15ed8e2b7939b9fa91c2b351f0"
            "4000f5024053f6f7a98f452f5091804c6dea98f69b5885aeaf5c2e88d5f125b7eafab0d43bd21c28c7b627dec1c5ee08"
            "5d8b557fa882a06d9ff6a100e846f419a0989c21f102400874620bc61d826ee03b27355dd855409678445894a8d9c853"
            "714a87191386dbd8c8d038feae9639fb6a03425bef7a983799ee5cb268d9c1a42e16b704a7c9610240012cba93e7baca"
            "217e7370bac158a4acba1dc3eb0536de3e29170de598fc7d491e1848bf5790e75191bc825ee7028169df0082045b322f"
            "45b136dd111b7096b7";

    const char* const rsa1024_signature_hex =
            "33f4c64ca302c012ab6f415d355279a4efe5014a702fb0d980cf29010d70c3fae3efac5fb20a31c970a6112f8ac56021"
            "ad28ad04203c52e8e268e1590b2700e5f9599a9ea8520dc088ba055135fe01d587ea230edfb5f314287c6b13c5273b1f"
            "1b93964c18a68a574cb0ab603a9b730d97a4c1b795e2cf018cfd4d31c009cd21";

    byte_vector decode(const char* const text) {
        const optional<byte_vector> decoded = from_hex(string_view(text));
        if (!decoded.has_value()) {
            return byte_vector();
        }
        return *decoded;
    }

    byte_vector digest_of(const char* const text) {
        const string_view view(text);
        return SHA256::hash(const_byte_view(reinterpret_cast<const byte_t*>(view.data()), view.size()));
    }

    byte_vector tampered(const byte_vector& data) {
        byte_vector copy = data;
        copy[copy.size() - 1] = static_cast<byte_t>(copy[copy.size() - 1] ^ 0x01U);
        return copy;
    }

    optional<rsa_public_key> load_public_key() {
        const byte_vector der = decode(public_spki_hex);
        return rsa_public_key::parse(der.view());
    }

    optional<rsa_private_key> load_private_key() {
        const byte_vector der = decode(private_pkcs8_hex);
        return rsa_private_key::parse(der.view());
    }
} // namespace

TEST(RsaPublicKeyTest, ParsesSubjectPublicKeyInfo) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    EXPECT_EQ(key->bit_length(), static_cast<size_t>(2048));
    EXPECT_EQ(key->modulus_size(), static_cast<size_t>(256));
}

TEST(RsaPublicKeyTest, ParsesPkcs1PublicKey) {
    const byte_vector der = decode(public_pkcs1_hex);
    const optional<rsa_public_key> key = rsa_public_key::parse(der.view());
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    EXPECT_EQ(key->bit_length(), static_cast<size_t>(2048));
}

TEST(RsaPublicKeyTest, DefaultConstructedKeyIsInvalid) {
    const rsa_public_key key;
    EXPECT_FALSE(key.is_valid());
    EXPECT_EQ(key.bit_length(), static_cast<size_t>(0));
    EXPECT_EQ(key.modulus_size(), static_cast<size_t>(0));
}

TEST(RsaPrivateKeyTest, ParsesPkcs8PrivateKey) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    EXPECT_EQ(key->bit_length(), static_cast<size_t>(2048));
    const rsa_public_key public_key = key->public_key();
    EXPECT_TRUE(public_key.is_valid());
    EXPECT_EQ(public_key.bit_length(), key->bit_length());
    EXPECT_EQ(public_key.modulus_size(), static_cast<size_t>(256));
}

TEST(RsaPrivateKeyTest, ParsesPkcs1PrivateKey) {
    const byte_vector der = decode(private_pkcs1_hex);
    const optional<rsa_private_key> key = rsa_private_key::parse(der.view());
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    EXPECT_EQ(key->bit_length(), static_cast<size_t>(2048));
}

TEST(RsaPrivateKeyTest, DefaultConstructedKeyIsInvalid) {
    const rsa_private_key key;
    EXPECT_FALSE(key.is_valid());
    EXPECT_THROW(static_cast<void>(key.public_key()), value_exception);
}

TEST(RsaPkcs1VerifyTest, AcceptsOpensslSignature) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    EXPECT_EQ(digest, decode(digest_hex));
    const byte_vector signature = decode(pkcs1_signature_hex);
    EXPECT_TRUE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
}

TEST(RsaPkcs1VerifyTest, RejectsTamperedSignature) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature = tampered(decode(pkcs1_signature_hex));
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
}

TEST(RsaPkcs1VerifyTest, RejectsDifferentDigest) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(other_message);
    const byte_vector signature = decode(pkcs1_signature_hex);
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
}

TEST(RsaPkcs1VerifyTest, RejectsWrongLengths) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature = decode(pkcs1_signature_hex);
    const const_byte_view short_digest(digest.data(), digest.size() - 1);
    const const_byte_view short_signature(signature.data(), signature.size() - 1);
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, short_digest, signature.view()));
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), short_signature));
}

TEST(RsaPssVerifyTest, AcceptsOpensslSignature) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature = decode(pss_signature_hex);
    EXPECT_TRUE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 32));
}

TEST(RsaPssVerifyTest, RejectsWrongSaltLength) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature = decode(pss_signature_hex);
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 20));
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 31));
}

TEST(RsaPssVerifyTest, RejectsTamperedSignature) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature = tampered(decode(pss_signature_hex));
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 32));
}

TEST(RsaSignTest, Pkcs1SignatureMatchesOpenssl) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature = key->sign_pkcs1(digest_algorithm::sha256, digest.view());
    EXPECT_EQ(signature, decode(pkcs1_signature_hex));
    EXPECT_EQ(signature.size(), static_cast<size_t>(256));
}

TEST(RsaSignTest, Pkcs1SignatureRejectsOtherDigest) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature = key->sign_pkcs1(digest_algorithm::sha256, digest.view());
    const byte_vector other_digest = digest_of(other_message);
    const rsa_public_key public_key = key->public_key();
    EXPECT_TRUE(public_key.verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
    EXPECT_FALSE(public_key.verify_pkcs1(digest_algorithm::sha256, other_digest.view(), signature.view()));
}

TEST(RsaSignTest, PssSignatureVerifies) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const rsa_public_key public_key = key->public_key();
    const byte_vector digest = digest_of(message);
    const byte_vector signature = key->sign_pss(digest_algorithm::sha256, digest.view(), 32);
    EXPECT_EQ(signature.size(), static_cast<size_t>(256));
    EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 32));
    EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 20));
    const byte_vector other_digest = digest_of(other_message);
    EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, other_digest.view(), signature.view(), 32));
}

TEST(RsaSignTest, RejectsDigestLengthMismatch) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const const_byte_view short_digest(digest.data(), digest.size() - 1);
    EXPECT_THROW(static_cast<void>(key->sign_pkcs1(digest_algorithm::sha256, short_digest)), value_exception);
    EXPECT_THROW(static_cast<void>(key->sign_pss(digest_algorithm::sha256, short_digest, 32)), value_exception);
}

TEST(RsaKeygenTest, GeneratesUsableKey) {
    const rsa_private_key key = rsa_private_key::generate(2048);
    EXPECT_TRUE(key.is_valid());
    EXPECT_EQ(key.bit_length(), static_cast<size_t>(2048));
    const rsa_public_key public_key = key.public_key();
    const byte_vector digest = digest_of(message);
    const byte_vector signature = key.sign_pkcs1(digest_algorithm::sha256, digest.view());
    EXPECT_EQ(signature.size(), static_cast<size_t>(256));
    EXPECT_TRUE(public_key.verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
    const byte_vector pss_signature = key.sign_pss(digest_algorithm::sha256, digest.view(), 32);
    EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), pss_signature.view(), 32));
    EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), pss_signature.view(), 16));
}

TEST(RsaKeygenTest, RejectsUnsupportedSizes) {
    EXPECT_THROW(static_cast<void>(rsa_private_key::generate(1024)), value_exception);
    EXPECT_THROW(static_cast<void>(rsa_private_key::generate(2047)), value_exception);
    EXPECT_THROW(static_cast<void>(rsa_private_key::generate(4095)), value_exception);
    EXPECT_THROW(static_cast<void>(rsa_private_key::generate(8192)), value_exception);
}

TEST(RsaParseTest, RejectsMalformedInput) {
    const byte_vector spki = decode(public_spki_hex);
    const byte_vector pkcs8 = decode(private_pkcs8_hex);
    EXPECT_FALSE(rsa_public_key::parse(const_byte_view()).has_value());
    EXPECT_FALSE(rsa_private_key::parse(const_byte_view()).has_value());
    EXPECT_FALSE(rsa_public_key::parse(const_byte_view(spki.data(), spki.size() - 1)).has_value());
    EXPECT_FALSE(rsa_public_key::parse(const_byte_view(spki.data(), spki.size() / 2)).has_value());
    EXPECT_FALSE(rsa_private_key::parse(const_byte_view(pkcs8.data(), pkcs8.size() - 8)).has_value());
    EXPECT_FALSE(rsa_private_key::parse(const_byte_view(pkcs8.data(), pkcs8.size() / 2)).has_value());
    const byte_t garbage[] = {0x01, 0x02, 0x03, 0x04, 0x05};
    EXPECT_FALSE(rsa_public_key::parse(const_byte_view(garbage, sizeof(garbage))).has_value());
    EXPECT_FALSE(rsa_private_key::parse(const_byte_view(garbage, sizeof(garbage))).has_value());
    byte_vector trailing = spki;
    trailing.push_back(0x00);
    EXPECT_FALSE(rsa_public_key::parse(trailing.view()).has_value());
    byte_vector private_trailing = pkcs8;
    private_trailing.push_back(0x00);
    EXPECT_FALSE(rsa_private_key::parse(private_trailing.view()).has_value());
}

TEST(RsaRangeTest, Accepts1024BitKeyForVerification) {
    const byte_vector spki = decode(rsa1024_public_spki_hex);
    const optional<rsa_public_key> key = rsa_public_key::parse(spki.view());
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    EXPECT_EQ(key->bit_length(), static_cast<size_t>(1024));
    EXPECT_EQ(key->modulus_size(), static_cast<size_t>(128));
    const byte_vector digest = digest_of(message);
    const byte_vector signature = decode(rsa1024_signature_hex);
    EXPECT_TRUE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
}

TEST(RsaRangeTest, Rejects1024BitKeyForSigning) {
    const byte_vector der = decode(rsa1024_private_pkcs8_hex);
    const optional<rsa_private_key> key = rsa_private_key::parse(der.view());
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    const byte_vector digest = digest_of(message);
    EXPECT_THROW(static_cast<void>(key->sign_pkcs1(digest_algorithm::sha256, digest.view())), value_exception);
    EXPECT_THROW(static_cast<void>(key->sign_pss(digest_algorithm::sha256, digest.view(), 32)), value_exception);
}

TEST(RsaDigestTest, SupportsSha384AndSha512) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const rsa_public_key public_key = key->public_key();
    const string_view view(message);
    const const_byte_view message_view(reinterpret_cast<const byte_t*>(view.data()), view.size());

    const byte_vector digest384 = SHA384::hash(message_view);
    const byte_vector signature384 = key->sign_pkcs1(digest_algorithm::sha384, digest384.view());
    EXPECT_TRUE(public_key.verify_pkcs1(digest_algorithm::sha384, digest384.view(), signature384.view()));
    const byte_vector pss384 = key->sign_pss(digest_algorithm::sha384, digest384.view(), 32);
    EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha384, digest384.view(), pss384.view(), 32));

    const byte_vector digest512 = SHA512::hash(message_view);
    const byte_vector signature512 = key->sign_pkcs1(digest_algorithm::sha512, digest512.view());
    EXPECT_TRUE(public_key.verify_pkcs1(digest_algorithm::sha512, digest512.view(), signature512.view()));
    const byte_vector pss512 = key->sign_pss(digest_algorithm::sha512, digest512.view(), 32);
    EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha512, digest512.view(), pss512.view(), 32));
}
