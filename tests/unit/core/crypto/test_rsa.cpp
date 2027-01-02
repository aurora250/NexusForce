#include "../../../../src/core/crypto/crypto_internal.hpp"
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
#include <helper/crypto.hpp>
using namespace test;
using namespace neforce;

namespace {
    constexpr string_view message = "NeForce RSA test message";
    constexpr string_view other_message = "NeForce RSA other message";

    constexpr string_view public_spki_hex =
            "30820122300d06092a864886f70d01010105000382010f003082010a0282010100b4f344161e68f3989d79f235a70e0b"
            "f1dbdb67f6e47668e76347e2d27e629629183ddefde8ad6d460d758cfbbe2d6b5c7ad5c32b3d0a35401b55dfd0aac42a"
            "105d422bf7d9dd468f5e7a6f200ad164dfab6c356e910ab6cbef1288ade0f94cabeae192c92aa2870e2a8d6a82a42595"
            "e2c9e9968081e3a5ee7b9dad3898abbf5a86192199d1c1fa9294a2735fb433f46aa791bc812ef2463723213f621e78c0"
            "40cab9aaae472b9c818d33d772f80c68a531bffeebffa2d5cc5fda65117f84695f35947f1fa4833199d9b5dcd66a9c93"
            "469d3d46fe4eb75daf1903c441f58b513f537567e2a31363cf88b141d84f3c7d07d44d32066416ec6ea5e57b77813dca"
            "490203010001";

    constexpr string_view public_pkcs1_hex =
            "3082010a0282010100b4f344161e68f3989d79f235a70e0bf1dbdb67f6e47668e76347e2d27e629629183ddefde8ad6d"
            "460d758cfbbe2d6b5c7ad5c32b3d0a35401b55dfd0aac42a105d422bf7d9dd468f5e7a6f200ad164dfab6c356e910ab6"
            "cbef1288ade0f94cabeae192c92aa2870e2a8d6a82a42595e2c9e9968081e3a5ee7b9dad3898abbf5a86192199d1c1fa"
            "9294a2735fb433f46aa791bc812ef2463723213f621e78c040cab9aaae472b9c818d33d772f80c68a531bffeebffa2d5"
            "cc5fda65117f84695f35947f1fa4833199d9b5dcd66a9c93469d3d46fe4eb75daf1903c441f58b513f537567e2a31363"
            "cf88b141d84f3c7d07d44d32066416ec6ea5e57b77813dca490203010001";

    constexpr string_view private_pkcs8_hex =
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

    constexpr string_view private_pkcs1_hex =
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

    constexpr string_view pkcs1_signature_hex =
            "18060413206fb4df84954f7ef5909d1d2c4be2dad2249e4c04688442c4443fc763a270973e0f30d7001c73828c48bf54"
            "52b98181bf137ae7668d162934f8b14b2fd4f57a60727431c768e444940f39e015ce1061ebf59108a630ec96d918f67b"
            "b4ed4304adeedf75e9265cfa20b19283d5aa59cb3fa02889288a84f83fc6a0a838a958c893af0777fc8a5d23f2ca0330"
            "ee82406f9616786cf21dcc347cd80f0685f35c23eb7a3691ea4c049e933609f7fb6cc62574cd0fa921fa63d4f8b67eff"
            "eda18c057908f3246a475eb0ca8c76492be46bc0a76b68a355392ecafbb182b8d7278a950a2ccd6bbc86620f61bf78c4"
            "131d9a27b42f986f7622cb1939fe918f";

    constexpr string_view pss_signature_hex =
            "45719bc90dbab595fdacc3b5f022ac99affd4810627bedf891118e2d58c21ecd22514d3f51aa6d9678a3c8bd475e30ae"
            "74a8d4e8e9bc0d9b5bfe45aa749e49bc270fb710ce144bc37b734d7eb208b559d294c81548fbbfadb7e85bd3682b0788"
            "a610fd845dea807be4362805784a54378ad07f7322e125d07dca9ffe0a45120cccb261a16a3fdd94822901f10130b6fb"
            "2d800e9e8560efb457fcdca2fe072f4fab01a233528d2a519fe2a7ef3942924178fc4d1f5d8168355a4f01ec672623f8"
            "2804fb882270772f7a45496e93fa8a537aba8ae3efb8be1205b6b3f59702c146bc35cf9238f37595a9d2cf68689892b8"
            "c2d6272396569bcfe64ae6049d03aebc";

    constexpr string_view digest_hex = "546aedf824658353dabbf6cb4533629c5b6cbbce2d3e3f3661bf655fbd6dc9b7";

    constexpr string_view pkcs1_no_null_signature_hex =
            "4ff0344e780cee01293d2ab1254e055c6803753f653d04f89df287bc743f37feebe3ba6ececa0364e585db3215236b39"
            "636c4740ce3ff9fa08dd983f0091a444b417c75050827641f017339fd74ef18ab5b5390e89db44df88a0b51e0063e41d"
            "89399b9d6d0a43508420ca87f83b8290c27fdf6b2e30b48a85288467cf03605fa9acb0ea79db87c74a9c777f36759094"
            "2f9004bafa80552f1b52f2345613a0e253b689a00a2695c77b4e9fb2cbb95427c7156c17ee772267a545276d124708e9"
            "7fe1dc7894f586fbede117556fa45faef23408350143a2052d3837d7e61ac2f8349dcdacb2824aaac0d6565f4993c222"
            "1d7e03d6954ad642a80f8d01767d6142";


    constexpr string_view rsa1024_public_spki_hex =
            "30819f300d06092a864886f70d010101050003818d0030818902818100d760f2cde072978d1122a8fe82bbe5a888d144"
            "40121f8bd800f2e0f4be13ed95c2894cc6780e6862efdf658161ed3c9859c7c79ea6796c48786a9097c05cb52f092ae3"
            "52b9d470c5a18d609addf319a9b4fd744fa94e703bffeb8cdf079113f03566a12e99ef38f8afaa8eca48e4d69984bc5b"
            "3920583e1394d83820c6d25eab0203010001";

    constexpr string_view rsa1024_private_pkcs8_hex =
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

    constexpr string_view rsa1024_signature_hex =
            "33f4c64ca302c012ab6f415d355279a4efe5014a702fb0d980cf29010d70c3fae3efac5fb20a31c970a6112f8ac56021"
            "ad28ad04203c52e8e268e1590b2700e5f9599a9ea8520dc088ba055135fe01d587ea230edfb5f314287c6b13c5273b1f"
            "1b93964c18a68a574cb0ab603a9b730d97a4c1b795e2cf018cfd4d31c009cd21";

    constexpr string_view rsa2049_private_pkcs1_hex =
            "308204a50201000282010101c055188c1084eb695b3bf8a19f513f3aa639fa491b91fe8ee23ee60ccadf84103e1f4ff7773d"
            "e0fd5e4ecb6bf56699f3f25fe8fdeac6d07cf8d618be11fada5595bf9c86943030c15d2f8b511e6c9470f8873a0e9588e1b0"
            "98b1a86ff7430bf74982185536d7c451c622a719697cbb2c5092c129495ab91070b2ab463902e237d2472b3a1af94ceee65f"
            "66ea2584106ede1f553eb4d0618a254f5ec162ad14a515dc9b8eeb74657a80be3741c8b442cf1ef2b2c2ce7187d256671e49"
            "2cde9c61cb5b3bd5cc2a7a144556fe77cb5f725eac4ac101fcd1d98cb2bdd42c66bee3adcedae6902c8f591c177bc2a2c763"
            "c3131ecc6b7ffeb5fcf98ee7f25a61335ae102030100010282010100b9f311815680aadb41d9f7dfa122a3a501b8de546039"
            "0769dff0d29dcfaf3129437add41f89513b242e14f81f180a2ae09833a31c6a4bb687a14e2a242f6d683d4de6a5f6f2b25ad"
            "ada6c093de988e60e4d3c182b706d504d7f027ba78c5b83ad2a440cf6735cad957e29b87f0b6a933521fec39e190dd5d3241"
            "08c4d1749eb9facf6597a015d1ba116558bd2d7fd2106695efa271eeba3760ba99dbd7438892065dd62a176ed79da5207745"
            "201a7167a863cad3f48ec4ff92f52eed0f7ee2ca7fd9583adf9c43521d503adbf8152e7caf715fbf30ce700ad5174fd4dd67"
            "b4bbe52590198b2d6d5d998c62a6397847b199e36e6a9a542d400aebc6952d467da102818101dc9da1605ebd96e3731133f8"
            "4ec4dd4b04b1b06707aa74288fb7c59f898e9e7706e525c3522949ce2f844b2d50a65eb76042a832ff21a5a75014460a3116"
            "80670187d3ce2cd078c69c587d2cfca80e1841e39de7ca4cd25d1c24ae4c764046360ac86c3b907ac11d0650c6b46a1276e7"
            "3d0d145dbfe5cf5fa9725f07f291088d02818100f0cef6392483b90f3ea541f88acf408c9715b25351e5430bda532e288fdf"
            "27c9e60e60e828702ade821ac855454b9a32bd2123d2bd6938d91b7cf68d045f13bc3a5f51c379b00ed7c74c4bcbce6c4987"
            "79cf66e816a08547e9e89215fcb1e77a6c438d7ec0ab6d6131a8febb5fd63b25112f817edfaf1ffb0cff6c0569c238a50281"
            "810084a65a83b7da8c64416248549397b6ff6a0f0a49a2988e3bbbc429fc7d0c748e2c1d1aa581f87bd226e76b04f1ad5c2f"
            "2d5b5ff4d18d4bcd853c1f4236e74c555ed7aedb731d927fb483ec52d8feeced536946497cc464c8054d303597b3cbd6bea9"
            "89760a801fbf3442c70aef7ab41d27a0bc4a5b5e5a9905500fa2e69ff70102818059521b2884efcb13e983b8ddacf7451520"
            "f16e4cd382bb84c8fdb3905e154317f39a7fbd7d4a65cc54ec044504c80f3124d0070ea32d4565da7956a665e9b2534e3f8e"
            "ff77c2a32ecc80f3586c7fe422393f82073265662a8f8bb1ac3027f91982d0e7ca0d4348f6154a7efa17894a34ec93f76f8d"
            "1ed338f6d0434c1ab76cf502818100f79fe1ba175012169a768676030da2d0cd7f0d9ddc7c0fad8b4439c6bda2c5a6952453"
            "ae88f7b0aacf909276e2b16c3613b59c46e3c42ec9edc42ed1827df0f695c4a2684fbe9c05e9fd11f119b8446838151eb30f"
            "ae66bbd062ddff557d8bf03536133e15de5c6878437854274bdbb249a7fd3ddd8400c154b9ba66db3a6175";

    byte_vector decode(const string_view text) {
        const optional<byte_vector> decoded = from_hex(text);
        if (!decoded.has_value()) {
            return byte_vector();
        }
        return *decoded;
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

    size_t modulus_size_of(const rsa_public_key& key) { return key.modulus_size(); }

    byte_vector bytes_of(const byte_t* data, const size_t size) {
        byte_vector result;
        for (size_t i = 0; i < size; ++i) {
            result.push_back(data[i]);
        }
        return result;
    }

    void append_all(byte_vector& target, const byte_vector& source) {
        for (size_t i = 0; i < source.size(); ++i) {
            target.push_back(source[i]);
        }
    }

    byte_vector make_tlv(const byte_t tag, const byte_vector& content) {
        byte_vector out;
        out.push_back(tag);
        const size_t length = content.size();
        if (length < 0x80U) {
            out.push_back(static_cast<byte_t>(length));
        } else if (length <= 0xFFU) {
            out.push_back(0x81);
            out.push_back(static_cast<byte_t>(length));
        } else {
            out.push_back(0x82);
            out.push_back(static_cast<byte_t>((length >> 8) & 0xFFU));
            out.push_back(static_cast<byte_t>(length & 0xFFU));
        }
        append_all(out, content);
        return out;
    }

    byte_vector make_sequence(const vector<byte_vector>& elements) {
        byte_vector content;
        for (size_t i = 0; i < elements.size(); ++i) {
            append_all(content, elements[i]);
        }
        return make_tlv(static_cast<byte_t>(asn1_tag::sequence), content);
    }

    byte_vector integer_der(const bigint& value) {
        der_writer writer;
        writer.write_integer(value);
        return writer.finish();
    }

    byte_vector raw_integer(const byte_vector& content) { return make_tlv(0x02, content); }

    byte_vector rsa_oid_content() {
        const byte_t oid[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01};
        return bytes_of(oid, sizeof(oid));
    }

    byte_vector sha256_oid_content() {
        const byte_t oid[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01};
        return bytes_of(oid, sizeof(oid));
    }

    byte_vector sha384_oid_content() {
        const byte_t oid[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02};
        return bytes_of(oid, sizeof(oid));
    }

    byte_vector unknown_oid_content() {
        const byte_t oid[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x7F};
        return bytes_of(oid, sizeof(oid));
    }

    byte_vector algorithm_identifier_der(const byte_vector& oid_content, const bool with_null = true) {
        vector<byte_vector> parts;
        parts.push_back(make_tlv(0x06, oid_content));
        if (with_null) {
            parts.push_back(make_tlv(0x05, byte_vector()));
        }
        return make_sequence(parts);
    }

    byte_vector rsa_algorithm_der() { return algorithm_identifier_der(rsa_oid_content()); }

    byte_vector digest_info_der(const byte_vector& oid_content, const byte_vector& digest,
                                const bool with_null = true) {
        vector<byte_vector> parts;
        parts.push_back(algorithm_identifier_der(oid_content, with_null));
        parts.push_back(make_tlv(0x04, digest));
        return make_sequence(parts);
    }

    byte_vector bit_string_der(const byte_t unused_bits, const byte_vector& inner) {
        byte_vector content;
        content.push_back(unused_bits);
        append_all(content, inner);
        return make_tlv(0x03, content);
    }

    byte_vector build_spki(const byte_vector& algorithm, const byte_vector& bit_string) {
        vector<byte_vector> parts;
        parts.push_back(algorithm);
        parts.push_back(bit_string);
        return make_sequence(parts);
    }

    byte_vector pkcs1_encoded_block(const byte_vector& digest_info) {
        byte_vector encoded;
        encoded.push_back(0x00);
        encoded.push_back(0x01);
        const size_t padding = static_cast<size_t>(256) - digest_info.size() - 3;
        for (size_t i = 0; i < padding; ++i) {
            encoded.push_back(0xFF);
        }
        encoded.push_back(0x00);
        append_all(encoded, digest_info);
        return encoded;
    }

    struct raw_private_key_components {
        bigint modulus;
        bigint private_exponent;
    };

    raw_private_key_components load_raw_private_key() {
        const byte_vector der = decode(private_pkcs1_hex);
        der_reader reader(der.view());
        asn1_element outer;
        asn1_element version;
        asn1_element modulus;
        asn1_element public_exponent;
        asn1_element private_exponent;
        reader.next(outer);
        reader.enter(outer);
        reader.next(version);
        reader.next(modulus);
        reader.next(public_exponent);
        reader.next(private_exponent);
        raw_private_key_components result;
        result.modulus = bigint::from_bytes(modulus.value);
        result.private_exponent = bigint::from_bytes(private_exponent.value);
        return result;
    }

    byte_vector raw_sign_encoded(const byte_vector& encoded) {
        const raw_private_key_components key = load_raw_private_key();
        const bigint message = bigint::from_bytes(encoded.view());
        return message.mod_exp(key.private_exponent, key.modulus).to_bytes(256);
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

TEST(RsaPkcs1VerifyTest, AcceptsDigestInfoWithoutNullParameters) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = decode(digest_hex);
    const byte_vector signature = decode(pkcs1_no_null_signature_hex);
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

TEST(RsaSignTest, RepeatedCrtSigningRemainsCorrectUnderPublicCachePressure) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const rsa_public_key public_key = key->public_key();
    const byte_vector digest = digest_of(message);
    const byte_vector other_digest = digest_of(other_message);
    for (size_t i = 0; i < 8; ++i) {
        const bigint modulus = bigint(static_cast<uint64_t>(65537 + i * 2));
        EXPECT_EQ(bigint(3).mod_mul(bigint(5), modulus).compare(bigint(15)), 0);
    }
    const byte_vector expected = key->sign_pkcs1(digest_algorithm::sha256, digest.view());
    for (size_t i = 0; i < 8; ++i) {
        const byte_vector signature = key->sign_pkcs1(digest_algorithm::sha256, digest.view());
        EXPECT_EQ(signature, expected);
        EXPECT_TRUE(public_key.verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
        const byte_vector pss_signature = key->sign_pss(digest_algorithm::sha256, digest.view(), i);
        EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), pss_signature.view(), i));
        EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, other_digest.view(), pss_signature.view(), i));
    }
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

TEST(RsaKeygenTest, SecretPrimesDoNotEnterPublicMontgomeryCache) {
    for (size_t i = 0; i < 16; ++i) {
        const bigint modulus = bigint(static_cast<uint64_t>(65537 + i * 2));
        EXPECT_EQ(bigint(3).mod_mul(bigint(5), modulus).compare(bigint(15)), 0);
    }
    const rsa_private_key key = rsa_private_key::generate(2048);
    EXPECT_TRUE(key.is_valid());
    EXPECT_FALSE(rsa_keygen_access::public_cache_contains_primes(key));
}

TEST(RsaKeygenTest, RejectsUnsupportedSizes) {
    EXPECT_THROW(static_cast<void>(rsa_private_key::generate(1024)), value_exception);
    EXPECT_THROW(static_cast<void>(rsa_private_key::generate(2047)), value_exception);
    EXPECT_THROW(static_cast<void>(rsa_private_key::generate(4095)), value_exception);
    EXPECT_THROW(static_cast<void>(rsa_private_key::generate(8192)), value_exception);
}

TEST(RsaKeygenTest, Generates3072And4096BitKeys) {
    const rsa_private_key key3072 = rsa_private_key::generate(3072);
    EXPECT_TRUE(key3072.is_valid());
    EXPECT_EQ(key3072.bit_length(), static_cast<size_t>(3072));
    EXPECT_TRUE(key3072.public_key().is_valid());
    EXPECT_FALSE(rsa_keygen_access::public_cache_contains_primes(key3072));
    const rsa_private_key key4096 = rsa_private_key::generate(4096);
    EXPECT_TRUE(key4096.is_valid());
    EXPECT_EQ(key4096.bit_length(), static_cast<size_t>(4096));
    EXPECT_TRUE(key4096.public_key().is_valid());
    EXPECT_FALSE(rsa_keygen_access::public_cache_contains_primes(key4096));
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

TEST(RsaParseTest, RejectsInvalidKeyParametersAndMalformedDer) {
    auto build_public = [](const byte_vector& modulus_bytes, const uint32_t exponent) {
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(bigint::from_bytes(const_byte_view(modulus_bytes.data(), modulus_bytes.size())));
        writer.write_integer(bigint(exponent));
        writer.end_sequence();
        return writer.finish();
    };
    const byte_vector small_modulus(64, 0xFF);
    EXPECT_FALSE(rsa_public_key::parse(build_public(small_modulus, 65537).view()).has_value());

    byte_vector even_modulus(128, 0xFF);
    even_modulus.back() = 0xFE;
    EXPECT_FALSE(rsa_public_key::parse(build_public(even_modulus, 65537).view()).has_value());

    const byte_vector valid_sized(128, 0xFF);
    EXPECT_FALSE(rsa_public_key::parse(build_public(valid_sized, 2).view()).has_value());
    EXPECT_FALSE(rsa_public_key::parse(build_public(valid_sized, 1).view()).has_value());
    const optional<rsa_public_key> accepted = rsa_public_key::parse(build_public(valid_sized, 65537).view());
    ASSERT_TRUE(accepted.has_value());
    EXPECT_TRUE(accepted->is_valid());
    EXPECT_EQ(accepted->bit_length(), static_cast<size_t>(1024));

    const byte_vector negative_integer = {0x30, 0x06, 0x02, 0x01, 0x80, 0x02, 0x01, 0x03};
    EXPECT_FALSE(rsa_public_key::parse(const_byte_view(negative_integer.data(), negative_integer.size())).has_value());
    const byte_vector non_minimal_integer = {0x30, 0x08, 0x02, 0x02, 0x00, 0x01, 0x02, 0x02, 0x00, 0x03};
    EXPECT_FALSE(
            rsa_public_key::parse(const_byte_view(non_minimal_integer.data(), non_minimal_integer.size())).has_value());
    const byte_vector wrong_outer = {0x31, 0x00};
    EXPECT_FALSE(rsa_public_key::parse(const_byte_view(wrong_outer.data(), wrong_outer.size())).has_value());

    const byte_vector spki = decode(public_spki_hex);
    byte_vector bad_oid = spki;
    const byte_t oid_suffix[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01};
    for (size_t i = 0; i + sizeof(oid_suffix) <= bad_oid.size(); ++i) {
        bool equal = true;
        for (size_t j = 0; j < sizeof(oid_suffix); ++j) {
            if (bad_oid[i + j] != oid_suffix[j]) {
                equal = false;
                break;
            }
        }
        if (equal) {
            bad_oid[i + sizeof(oid_suffix) - 1] = 0x05;
            break;
        }
    }
    EXPECT_FALSE(rsa_public_key::parse(bad_oid.view()).has_value());
}

TEST(RsaParseTest, RejectsMalformedPrivateKeyStructures) {
    auto build_private = [](const bigint& version, const bigint& private_exponent, const bigint& prime1,
                            const bigint& prime2, const bigint& coefficient) {
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(version);
        writer.write_integer(bigint::from_bytes(const_byte_view(byte_vector(128, 0xFF).data(), 128)));
        writer.write_integer(bigint(65537));
        writer.write_integer(private_exponent);
        writer.write_integer(prime1);
        writer.write_integer(prime2);
        writer.write_integer(bigint(1));
        writer.write_integer(bigint(1));
        writer.write_integer(coefficient);
        writer.end_sequence();
        return writer.finish();
    };
    const byte_vector modulus(128, 0xFF);
    const bigint modulus_value = bigint::from_bytes(const_byte_view(modulus.data(), modulus.size()));
    const bigint one(1);
    EXPECT_FALSE(rsa_private_key::parse(build_private(bigint(1), one, bigint(3), bigint(5), one).view()).has_value());
    EXPECT_FALSE(
            rsa_private_key::parse(build_private(bigint(0), bigint(0), bigint(3), bigint(5), one).view()).has_value());
    EXPECT_FALSE(rsa_private_key::parse(build_private(bigint(0), one, bigint(3), bigint(5), one).view()).has_value());
    const byte_vector non_crt = build_private(bigint(0), one, bigint(0), bigint(0), bigint(0));
    const optional<rsa_private_key> parsed = rsa_private_key::parse(non_crt.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(parsed->is_valid());
    EXPECT_EQ(parsed->bit_length(), static_cast<size_t>(1024));
    EXPECT_TRUE(parsed->public_key().is_valid());
    (void) modulus_value;

    der_writer bad_pkcs8;
    bad_pkcs8.begin_sequence();
    bad_pkcs8.write_integer(bigint(0));
    bad_pkcs8.write_octet_string(const_byte_view{});
    bad_pkcs8.end_sequence();
    const byte_vector pkcs8 = bad_pkcs8.finish();
    EXPECT_FALSE(rsa_private_key::parse(pkcs8.view()).has_value());
}

TEST(RsaParseTest, RejectsCrtPrimeProductOverflow) {
    byte_vector huge_prime(2048, 0xFF);
    huge_prime[0] = 0x7F;
    const bigint huge = bigint::from_bytes(huge_prime.view());
    const byte_vector modulus_bytes(128, 0xFF);
    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(bigint(0));
    writer.write_integer(bigint::from_bytes(modulus_bytes.view()));
    writer.write_integer(bigint(65537));
    writer.write_integer(bigint(1));
    writer.write_integer(huge);
    writer.write_integer(huge);
    writer.write_integer(bigint(1));
    writer.write_integer(bigint(1));
    writer.write_integer(bigint(1));
    writer.end_sequence();
    const byte_vector der = writer.finish();
    EXPECT_FALSE(rsa_private_key::parse(der.view()).has_value());
}

TEST(RsaVerifyTest, HandlesInvalidDigestsAndOutOfRangeSignatures) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature(modulus_size_of(*key), 0xFF);
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 32));
    EXPECT_FALSE(key->verify_pkcs1(static_cast<digest_algorithm>(99), digest.view(), digest.view()));
    EXPECT_FALSE(key->verify_pss(static_cast<digest_algorithm>(99), digest.view(), digest.view(), 0));
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest_algorithm::sha512, digest.view(),
                                 decode(pss_signature_hex).view(), 32));
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 1000));
    const rsa_public_key invalid;
    EXPECT_FALSE(invalid.verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
    EXPECT_FALSE(invalid.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 32));
}

TEST(RsaPrivateKeyTest, CopyMoveAndInvalidSigningInputs) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    rsa_private_key copied(*key);
    rsa_private_key assigned;
    assigned = copied;
    rsa_private_key moved(move(copied));
    rsa_private_key move_assigned;
    move_assigned = move(moved);
    EXPECT_TRUE(assigned.is_valid());
    EXPECT_TRUE(move_assigned.is_valid());
    EXPECT_FALSE(copied.is_valid());
    EXPECT_FALSE(moved.is_valid());
    EXPECT_EQ(copied.bit_length(), static_cast<size_t>(0));
    EXPECT_EQ(moved.bit_length(), static_cast<size_t>(0));
    const byte_vector digest = digest_of(message);
    EXPECT_THROW(static_cast<void>(copied.sign_pkcs1(digest_algorithm::sha256, digest.view())), value_exception);
    EXPECT_THROW(static_cast<void>(moved.sign_pss(digest_algorithm::sha256, digest.view(), 32)), value_exception);
    EXPECT_THROW(static_cast<void>(copied.public_key()), value_exception);
    EXPECT_THROW(static_cast<void>(moved.public_key()), value_exception);
    EXPECT_THROW(static_cast<void>(assigned.sign_pkcs1(static_cast<digest_algorithm>(99), digest.view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(assigned.sign_pss(static_cast<digest_algorithm>(99), digest.view(), 32)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(assigned.sign_pss(digest_algorithm::sha256, digest.view(), 100000)),
                 value_exception);
    const rsa_private_key empty;
    EXPECT_FALSE(empty.is_valid());
    EXPECT_EQ(empty.bit_length(), static_cast<size_t>(0));
    EXPECT_THROW(static_cast<void>(empty.sign_pkcs1(digest_algorithm::sha256, digest.view())), value_exception);
    EXPECT_THROW(static_cast<void>(empty.sign_pss(digest_algorithm::sha256, digest.view(), 32)), value_exception);
}

TEST(RsaPrivateKeyTest, CachedValidityFollowsCopyAndAssignment) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    rsa_private_key copied(*key);
    EXPECT_TRUE(copied.is_valid());
    rsa_private_key assigned;
    EXPECT_FALSE(assigned.is_valid());
    assigned = copied;
    EXPECT_TRUE(assigned.is_valid());
    EXPECT_EQ(assigned.bit_length(), static_cast<size_t>(2048));
    EXPECT_EQ(assigned.public_key().bit_length(), static_cast<size_t>(2048));
}

TEST(RsaPkcs1VerifyTest, RejectsMalformedEncodedBlocks) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    byte_vector first_byte(256, 0xFF);
    first_byte[0] = 0x01;
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), raw_sign_encoded(first_byte).view()));
    byte_vector second_byte(256, 0xFF);
    second_byte[0] = 0x00;
    second_byte[1] = 0x02;
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), raw_sign_encoded(second_byte).view()));
    byte_vector short_separator(256, 0x00);
    short_separator[0] = 0x00;
    short_separator[1] = 0x01;
    short_separator[2] = 0xFF;
    short_separator[3] = 0xFF;
    short_separator[4] = 0x00;
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), raw_sign_encoded(short_separator).view()));
    byte_vector non_zero_separator(256, 0x00);
    non_zero_separator[0] = 0x00;
    non_zero_separator[1] = 0x01;
    for (size_t i = 2; i < 12; ++i) {
        non_zero_separator[i] = 0xFF;
    }
    non_zero_separator[12] = 0x02;
    EXPECT_FALSE(
            key->verify_pkcs1(digest_algorithm::sha256, digest.view(), raw_sign_encoded(non_zero_separator).view()));
    byte_vector full_padding(256, 0xFF);
    full_padding[0] = 0x00;
    full_padding[1] = 0x01;
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), raw_sign_encoded(full_padding).view()));
    byte_vector minimal_separator(256, 0x00);
    minimal_separator[0] = 0x00;
    minimal_separator[1] = 0x01;
    for (size_t i = 2; i < 10; ++i) {
        minimal_separator[i] = 0xFF;
    }
    EXPECT_FALSE(
            key->verify_pkcs1(digest_algorithm::sha256, digest.view(), raw_sign_encoded(minimal_separator).view()));
}

TEST(RsaPkcs1VerifyTest, RejectsMalformedDigestInfo) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector other_digest = digest_of(other_message);
    const byte_vector valid_info = digest_info_der(sha256_oid_content(), digest);
    EXPECT_TRUE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(),
                                  raw_sign_encoded(pkcs1_encoded_block(valid_info)).view()));
    auto check_rejected = [&key, &digest](const byte_vector& digest_info) {
        const byte_vector signature = raw_sign_encoded(pkcs1_encoded_block(digest_info));
        EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
    };
    check_rejected(byte_vector());
    check_rejected(make_tlv(0x02, byte_vector{0x00}));
    {
        vector<byte_vector> parts;
        parts.push_back(make_tlv(0x02, byte_vector{0x00}));
        check_rejected(make_sequence(parts));
    }
    check_rejected(digest_info_der(sha384_oid_content(), digest));
    check_rejected(digest_info_der(unknown_oid_content(), digest));
    {
        vector<byte_vector> parts;
        vector<byte_vector> empty_alg;
        parts.push_back(make_sequence(empty_alg));
        parts.push_back(make_tlv(0x04, digest));
        check_rejected(make_sequence(parts));
    }
    {
        vector<byte_vector> parts;
        parts.push_back(algorithm_identifier_der(sha256_oid_content()));
        check_rejected(make_sequence(parts));
    }
    {
        vector<byte_vector> parts;
        parts.push_back(algorithm_identifier_der(sha256_oid_content()));
        parts.push_back(make_tlv(0x02, byte_vector{0x01}));
        check_rejected(make_sequence(parts));
    }
    {
        vector<byte_vector> parts;
        parts.push_back(algorithm_identifier_der(sha256_oid_content()));
        parts.push_back(make_tlv(0x04, byte_vector(31, 0xAA)));
        check_rejected(make_sequence(parts));
    }
    check_rejected(digest_info_der(sha256_oid_content(), other_digest));
    {
        vector<byte_vector> parts;
        parts.push_back(algorithm_identifier_der(sha256_oid_content()));
        parts.push_back(make_tlv(0x04, digest));
        parts.push_back(make_tlv(0x05, byte_vector()));
        check_rejected(make_sequence(parts));
    }
    byte_vector trailing_zero = valid_info;
    trailing_zero.push_back(0x00);
    check_rejected(trailing_zero);
    byte_vector trailing_zeros = valid_info;
    trailing_zeros.push_back(0x00);
    trailing_zeros.push_back(0x00);
    check_rejected(trailing_zeros);
    byte_vector trailing_data = valid_info;
    trailing_data.push_back(0x05);
    trailing_data.push_back(0x00);
    check_rejected(trailing_data);
}

TEST(RsaPssVerifyTest, RejectsInvalidParameterCombinations) {
    const optional<rsa_public_key> key = load_public_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const byte_vector signature = decode(pss_signature_hex);
    const const_byte_view short_digest(digest.data(), digest.size() - 1);
    const const_byte_view short_signature(signature.data(), signature.size() - 1);
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, static_cast<digest_algorithm>(99), digest.view(),
                                 signature.view(), 32));
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, short_digest, signature.view(), 32));
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), short_signature, 32));
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 255));
    EXPECT_FALSE(key->verify_pss(static_cast<digest_algorithm>(99), digest.view(), signature.view(), 32));
}

TEST(RsaPssVerifyTest, HandlesNonByteAlignedModulus) {
    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(bigint(1).shl(2048).add(bigint(1)));
    writer.write_integer(bigint(65537));
    writer.end_sequence();
    const byte_vector der = writer.finish();
    const optional<rsa_public_key> key = rsa_public_key::parse(der.view());
    ASSERT_TRUE(key.has_value());
    EXPECT_EQ(key->bit_length(), static_cast<size_t>(2049));
    EXPECT_EQ(key->modulus_size(), static_cast<size_t>(257));
    const byte_vector digest = digest_of(message);
    byte_vector signature(257, 0x00);
    signature[256] = 0x01;
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 32));
    EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
}

TEST(RsaSignTest, HandlesSaltLengthBoundaries) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const rsa_public_key public_key = key->public_key();
    const byte_vector digest = digest_of(message);
    const byte_vector signature = key->sign_pss(digest_algorithm::sha256, digest.view(), 222);
    EXPECT_EQ(signature.size(), static_cast<size_t>(256));
    EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 222));
    EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 221));
    EXPECT_THROW(static_cast<void>(key->sign_pss(digest_algorithm::sha256, digest.view(), 223)), value_exception);
    EXPECT_THROW(static_cast<void>(key->sign_pss(digest_algorithm::sha256, digest.view(), 255)), value_exception);
    EXPECT_THROW(static_cast<void>(key->sign_pss(digest_algorithm::sha256, digest.view(), 256)), value_exception);
    EXPECT_THROW(static_cast<void>(key->sign_pss(digest_algorithm::sha256, digest.view(), 257)), value_exception);
}

TEST(RsaSignTest, RejectsNonCrtKeyFailingSelfCheck) {
    bigint small(1);
    const uint32_t primes[] = {3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41};
    for (size_t i = 0; i < sizeof(primes) / sizeof(primes[0]); ++i) {
        small = small.mul(bigint(primes[i]));
    }
    const bigint modulus = small.mul(bigint(1).shl(2001).add(bigint(1)));
    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(bigint(0));
    writer.write_integer(modulus);
    writer.write_integer(bigint(65537));
    writer.write_integer(bigint(1));
    for (size_t i = 0; i < 5; ++i) {
        writer.write_integer(bigint(0));
    }
    writer.end_sequence();
    const byte_vector der = writer.finish();
    const optional<rsa_private_key> key = rsa_private_key::parse(der.view());
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    EXPECT_EQ(key->bit_length(), modulus.bit_length());
    const byte_vector digest = digest_of(message);
    for (size_t attempt = 0; attempt < 12; ++attempt) {
        EXPECT_THROW(static_cast<void>(key->sign_pkcs1(digest_algorithm::sha256, digest.view())), value_exception);
    }
    EXPECT_THROW(static_cast<void>(key->sign_pss(digest_algorithm::sha256, digest.view(), 32)), value_exception);
}

TEST(RsaDigestTest, SupportsSha1) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const rsa_public_key public_key = key->public_key();
    const string_view view(message);
    const const_byte_view message_view(reinterpret_cast<const byte_t*>(view.data()), view.size());
    const byte_vector digest = SHA1::hash(message_view);
    const byte_vector signature = key->sign_pkcs1(digest_algorithm::sha1, digest.view());
    EXPECT_EQ(signature.size(), static_cast<size_t>(256));
    EXPECT_TRUE(public_key.verify_pkcs1(digest_algorithm::sha1, digest.view(), signature.view()));
    const byte_vector pss = key->sign_pss(digest_algorithm::sha1, digest.view(), 20);
    EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha1, digest.view(), pss.view(), 20));
    EXPECT_FALSE(public_key.verify_pss(digest_algorithm::sha1, digest.view(), pss.view(), 32));
}

TEST(RsaRangeTest, SignsAndVerifies2049BitKey) {
    const byte_vector der = decode(rsa2049_private_pkcs1_hex);
    const optional<rsa_private_key> key = rsa_private_key::parse(der.view());
    ASSERT_TRUE(key.has_value());
    EXPECT_TRUE(key->is_valid());
    EXPECT_EQ(key->bit_length(), static_cast<size_t>(2049));
    const rsa_public_key public_key = key->public_key();
    EXPECT_EQ(public_key.modulus_size(), static_cast<size_t>(257));
    const byte_vector digest = digest_of(message);
    const byte_vector signature = key->sign_pkcs1(digest_algorithm::sha256, digest.view());
    EXPECT_EQ(signature.size(), static_cast<size_t>(257));
    EXPECT_TRUE(public_key.verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
    const byte_vector pss = key->sign_pss(digest_algorithm::sha256, digest.view(), 32);
    EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), pss.view(), 32));
    const byte_vector pss20 = key->sign_pss(digest_algorithm::sha256, digest.view(), 20);
    EXPECT_TRUE(public_key.verify_pss(digest_algorithm::sha256, digest.view(), pss20.view(), 20));
}

TEST(RsaParseTest, RejectsInvalidPublicKeyParameters) {
    auto build = [](const bigint& modulus, const bigint& exponent) {
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(modulus);
        writer.write_integer(exponent);
        writer.end_sequence();
        return writer.finish();
    };
    const byte_vector modulus_bytes(128, 0xFF);
    const bigint modulus = bigint::from_bytes(modulus_bytes.view());
    EXPECT_FALSE(rsa_public_key::parse(build(bigint(0), bigint(65537)).view()).has_value());
    EXPECT_FALSE(rsa_public_key::parse(build(modulus, bigint(0)).view()).has_value());
    EXPECT_FALSE(rsa_public_key::parse(build(modulus, bigint(1).shl(33).add(bigint(1))).view()).has_value());
    const optional<rsa_public_key> min_exponent = rsa_public_key::parse(build(modulus, bigint(3)).view());
    ASSERT_TRUE(min_exponent.has_value());
    EXPECT_TRUE(min_exponent->is_valid());
    const optional<rsa_public_key> max_exponent =
            rsa_public_key::parse(build(modulus, bigint(1).shl(32).add(bigint(1))).view());
    ASSERT_TRUE(max_exponent.has_value());
    EXPECT_TRUE(max_exponent->is_valid());
    const bigint max_modulus = bigint(1).shl(8191).add(bigint(1));
    const optional<rsa_public_key> accepted_max = rsa_public_key::parse(build(max_modulus, bigint(65537)).view());
    ASSERT_TRUE(accepted_max.has_value());
    EXPECT_EQ(accepted_max->bit_length(), static_cast<size_t>(8192));
    const bigint huge_modulus = bigint(1).shl(8192).add(bigint(1));
    EXPECT_FALSE(rsa_public_key::parse(build(huge_modulus, bigint(65537)).view()).has_value());
}

TEST(RsaParseTest, AcceptsPrivateKeysWithoutCompleteCrtParameters) {
    const byte_vector modulus_bytes(128, 0xFF);
    const bigint modulus = bigint::from_bytes(modulus_bytes.view());
    const bigint zero(0);
    const bigint one(1);
    auto build_private = [&](const bigint& prime1, const bigint& prime2, const bigint& exponent1,
                             const bigint& exponent2, const bigint& coefficient) {
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(bigint(0));
        writer.write_integer(modulus);
        writer.write_integer(bigint(65537));
        writer.write_integer(one);
        writer.write_integer(prime1);
        writer.write_integer(prime2);
        writer.write_integer(exponent1);
        writer.write_integer(exponent2);
        writer.write_integer(coefficient);
        writer.end_sequence();
        return writer.finish();
    };
    const optional<rsa_private_key> no_prime1 = rsa_private_key::parse(build_private(zero, one, one, one, one).view());
    ASSERT_TRUE(no_prime1.has_value());
    EXPECT_TRUE(no_prime1->is_valid());
    const optional<rsa_private_key> no_prime2 = rsa_private_key::parse(build_private(one, zero, one, one, one).view());
    ASSERT_TRUE(no_prime2.has_value());
    EXPECT_TRUE(no_prime2->is_valid());
    const optional<rsa_private_key> no_exponent1 =
            rsa_private_key::parse(build_private(one, one, zero, one, one).view());
    ASSERT_TRUE(no_exponent1.has_value());
    EXPECT_TRUE(no_exponent1->is_valid());
    const optional<rsa_private_key> no_exponent2 =
            rsa_private_key::parse(build_private(one, one, one, zero, one).view());
    ASSERT_TRUE(no_exponent2.has_value());
    EXPECT_TRUE(no_exponent2->is_valid());
    const optional<rsa_private_key> no_coefficient =
            rsa_private_key::parse(build_private(one, one, one, one, zero).view());
    ASSERT_TRUE(no_coefficient.has_value());
    EXPECT_TRUE(no_coefficient->is_valid());
}

TEST(RsaParseTest, RejectsMalformedPublicKeyContainers) {
    const byte_vector modulus_bytes(128, 0xFF);
    const bigint modulus = bigint::from_bytes(modulus_bytes.view());
    const byte_vector modulus_der = integer_der(modulus);
    const byte_vector exponent_der = integer_der(bigint(65537));
    const byte_vector inner_der = decode(public_pkcs1_hex);
    auto check_pkcs1 = [](const vector<byte_vector>& elements) {
        EXPECT_FALSE(rsa_public_key::parse(make_sequence(elements).view()).has_value());
    };
    vector<byte_vector> parts;
    check_pkcs1(parts);
    parts.push_back(make_tlv(0x05, byte_vector()));
    parts.push_back(exponent_der);
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(raw_integer(byte_vector()));
    parts.push_back(exponent_der);
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(raw_integer(byte_vector{0x80}));
    parts.push_back(exponent_der);
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(raw_integer(byte_vector{0x00, 0x01}));
    parts.push_back(exponent_der);
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(raw_integer(byte_vector(2049, 0x01)));
    parts.push_back(exponent_der);
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(modulus_der);
    check_pkcs1(parts);
    parts.push_back(exponent_der);
    parts.push_back(integer_der(bigint(1)));
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(modulus_der);
    parts.push_back(make_tlv(0x05, byte_vector()));
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(modulus_der);
    parts.push_back(raw_integer(byte_vector{0x80}));
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(modulus_der);
    parts.push_back(raw_integer(byte_vector()));
    check_pkcs1(parts);
    parts.clear();
    parts.push_back(modulus_der);
    parts.push_back(raw_integer(byte_vector{0x00, 0x01}));
    check_pkcs1(parts);

    const byte_vector valid_alg = rsa_algorithm_der();
    const byte_vector valid_bits = bit_string_der(0x00, inner_der);
    auto check_spki = [](const byte_vector& spki) { EXPECT_FALSE(rsa_public_key::parse(spki.view()).has_value()); };
    vector<byte_vector> spki_parts;
    vector<byte_vector> alg_parts;
    spki_parts.push_back(make_sequence(alg_parts));
    spki_parts.push_back(valid_bits);
    check_spki(make_sequence(spki_parts));
    alg_parts.clear();
    alg_parts.push_back(make_tlv(0x02, byte_vector{0x01}));
    spki_parts.clear();
    spki_parts.push_back(make_sequence(alg_parts));
    spki_parts.push_back(valid_bits);
    check_spki(make_sequence(spki_parts));
    const byte_vector accepted_alg = algorithm_identifier_der(rsa_oid_content(), false);
    const optional<rsa_public_key> accepted = rsa_public_key::parse(build_spki(accepted_alg, valid_bits).view());
    ASSERT_TRUE(accepted.has_value());
    EXPECT_TRUE(accepted->is_valid());
    byte_vector alg_content;
    append_all(alg_content, make_tlv(0x06, rsa_oid_content()));
    alg_content.push_back(0x30);
    check_spki(build_spki(make_tlv(0x30, alg_content), valid_bits));
    alg_content.clear();
    append_all(alg_content, make_tlv(0x06, rsa_oid_content()));
    append_all(alg_content, make_tlv(0x05, byte_vector()));
    append_all(alg_content, make_tlv(0x05, byte_vector()));
    check_spki(build_spki(make_tlv(0x30, alg_content), valid_bits));
    alg_content.clear();
    append_all(alg_content, make_tlv(0x06, rsa_oid_content()));
    append_all(alg_content, integer_der(bigint(1)));
    check_spki(build_spki(make_tlv(0x30, alg_content), valid_bits));
    alg_content.clear();
    append_all(alg_content, make_tlv(0x06, rsa_oid_content()));
    append_all(alg_content, make_tlv(0x05, byte_vector{0x00}));
    check_spki(build_spki(make_tlv(0x30, alg_content), valid_bits));
    vector<byte_vector> items;
    items.push_back(valid_alg);
    check_spki(make_sequence(items));
    items.clear();
    items.push_back(valid_alg);
    items.push_back(valid_bits);
    items.push_back(integer_der(bigint(1)));
    check_spki(make_sequence(items));
    check_spki(build_spki(valid_alg, make_tlv(0x04, byte_vector{0x00})));
    check_spki(build_spki(valid_alg, make_tlv(0x03, byte_vector())));
    check_spki(build_spki(valid_alg, make_tlv(0x03, byte_vector{0x00})));
    check_spki(build_spki(valid_alg, bit_string_der(0x01, inner_der)));
    check_spki(build_spki(valid_alg, make_tlv(0x03, byte_vector{0x00, 0x30})));
    check_spki(build_spki(valid_alg, bit_string_der(0x00, integer_der(bigint(1)))));
    byte_vector trailing_inner;
    trailing_inner.push_back(0x00);
    append_all(trailing_inner, inner_der);
    trailing_inner.push_back(0x00);
    check_spki(build_spki(valid_alg, make_tlv(0x03, trailing_inner)));
}

TEST(RsaParseTest, RejectsMalformedPrivateKeyContainers) {
    const byte_vector modulus_bytes(128, 0xFF);
    const bigint modulus = bigint::from_bytes(modulus_bytes.view());
    const byte_vector version_der = integer_der(bigint(0));
    const byte_vector modulus_der = integer_der(modulus);
    const byte_vector exponent_der = integer_der(bigint(65537));
    const byte_vector one_der = integer_der(bigint(1));
    const byte_vector valid_private_der = decode(private_pkcs1_hex);
    vector<byte_vector> base;
    base.push_back(version_der);
    base.push_back(modulus_der);
    base.push_back(exponent_der);
    base.push_back(one_der);
    base.push_back(one_der);
    base.push_back(one_der);
    base.push_back(one_der);
    base.push_back(one_der);
    base.push_back(one_der);
    auto check = [](const vector<byte_vector>& elements) {
        EXPECT_FALSE(rsa_private_key::parse(make_sequence(elements).view()).has_value());
    };
    vector<byte_vector> items;
    check(items);
    items.push_back(make_tlv(0x05, byte_vector()));
    items.push_back(modulus_der);
    check(items);
    items.clear();
    items.push_back(raw_integer(byte_vector{0x80}));
    items.push_back(modulus_der);
    check(items);
    items.clear();
    items.push_back(raw_integer(byte_vector()));
    items.push_back(modulus_der);
    check(items);
    items.clear();
    items.push_back(version_der);
    check(items);
    items.push_back(make_tlv(0x04, byte_vector()));
    check(items);
    items.clear();
    items.push_back(version_der);
    items.push_back(raw_integer(byte_vector()));
    check(items);
    items.clear();
    items.push_back(version_der);
    items.push_back(raw_integer(byte_vector{0x80}));
    check(items);
    items.clear();
    items.push_back(version_der);
    items.push_back(raw_integer(byte_vector{0x00, 0x01}));
    check(items);
    for (size_t count = 2; count <= 8; ++count) {
        vector<byte_vector> truncated;
        for (size_t i = 0; i < count; ++i) {
            truncated.push_back(base[i]);
        }
        check(truncated);
    }
    for (size_t index = 2; index <= 8; ++index) {
        vector<byte_vector> elements = base;
        elements[index] = raw_integer(byte_vector{0x80});
        check(elements);
    }
    {
        vector<byte_vector> elements = base;
        elements[2] = make_tlv(0x05, byte_vector());
        check(elements);
    }
    {
        vector<byte_vector> elements = base;
        elements.push_back(integer_der(bigint(1)));
        check(elements);
    }

    auto check_pkcs8_inner = [&](const byte_vector& inner) {
        vector<byte_vector> pkcs8;
        pkcs8.push_back(version_der);
        pkcs8.push_back(rsa_algorithm_der());
        pkcs8.push_back(make_tlv(0x04, inner));
        EXPECT_FALSE(rsa_private_key::parse(make_sequence(pkcs8).view()).has_value());
    };
    check_pkcs8_inner(byte_vector());
    check_pkcs8_inner(integer_der(bigint(1)));
    {
        byte_vector content = valid_private_der;
        content.push_back(0x00);
        check_pkcs8_inner(content);
    }
    {
        vector<byte_vector> empty_inner;
        check_pkcs8_inner(make_sequence(empty_inner));
    }
    {
        items.clear();
        items.push_back(make_tlv(0x05, byte_vector()));
        check_pkcs8_inner(make_sequence(items));
    }
    {
        items.clear();
        items.push_back(raw_integer(byte_vector{0x80}));
        items.push_back(modulus_der);
        check_pkcs8_inner(make_sequence(items));
    }
    {
        items.clear();
        items.push_back(integer_der(bigint(1)));
        items.push_back(modulus_der);
        check_pkcs8_inner(make_sequence(items));
    }
    {
        items.clear();
        items.push_back(version_der);
        check_pkcs8_inner(make_sequence(items));
    }
    {
        items.clear();
        items.push_back(version_der);
        items.push_back(make_tlv(0x05, byte_vector()));
        check_pkcs8_inner(make_sequence(items));
    }
    {
        items.clear();
        items.push_back(version_der);
        items.push_back(raw_integer(byte_vector()));
        check_pkcs8_inner(make_sequence(items));
    }
    {
        items.clear();
        items.push_back(version_der);
        items.push_back(modulus_der);
        check_pkcs8_inner(make_sequence(items));
    }
    {
        vector<byte_vector> pkcs8;
        pkcs8.push_back(version_der);
        pkcs8.push_back(algorithm_identifier_der(sha256_oid_content()));
        pkcs8.push_back(make_tlv(0x04, valid_private_der));
        check(pkcs8);
    }
    {
        vector<byte_vector> pkcs8;
        pkcs8.push_back(version_der);
        pkcs8.push_back(rsa_algorithm_der());
        check(pkcs8);
    }
    {
        vector<byte_vector> pkcs8;
        pkcs8.push_back(version_der);
        pkcs8.push_back(rsa_algorithm_der());
        pkcs8.push_back(make_tlv(0x04, valid_private_der));
        pkcs8.push_back(integer_der(bigint(1)));
        check(pkcs8);
    }
    {
        vector<byte_vector> pkcs8;
        pkcs8.push_back(version_der);
        pkcs8.push_back(rsa_algorithm_der());
        pkcs8.push_back(integer_der(bigint(1)));
        check(pkcs8);
    }
    {
        vector<byte_vector> pkcs8;
        pkcs8.push_back(version_der);
        pkcs8.push_back(rsa_algorithm_der());
        pkcs8.push_back(make_tlv(0x04, valid_private_der));
        const optional<rsa_private_key> accepted = rsa_private_key::parse(make_sequence(pkcs8).view());
        ASSERT_TRUE(accepted.has_value());
        EXPECT_TRUE(accepted->is_valid());
    }
}

TEST(RsaParseTest, RejectsAdditionalContainerShapes) {
    const byte_vector modulus_bytes(128, 0xFF);
    const bigint modulus = bigint::from_bytes(modulus_bytes.view());
    const byte_vector valid_alg = rsa_algorithm_der();
    const byte_vector inner_der = decode(public_pkcs1_hex);
    const byte_vector valid_bits = bit_string_der(0x00, inner_der);
    vector<byte_vector> empty_parts;
    const byte_vector empty_sequence = make_sequence(empty_parts);
    EXPECT_FALSE(rsa_public_key::parse(build_spki(valid_alg, bit_string_der(0x00, empty_sequence)).view()).has_value());
    const byte_vector empty_set = make_tlv(0x31, byte_vector());
    EXPECT_FALSE(rsa_private_key::parse(empty_set.view()).has_value());
    const byte_vector empty_octets = make_tlv(0x04, byte_vector());
    EXPECT_FALSE(rsa_private_key::parse(empty_octets.view()).has_value());
    auto build_private_modulus = [](const bigint& candidate) {
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(bigint(0));
        writer.write_integer(candidate);
        writer.write_integer(bigint(65537));
        writer.write_integer(bigint(1));
        for (size_t i = 0; i < 5; ++i) {
            writer.write_integer(bigint(0));
        }
        writer.end_sequence();
        return writer.finish();
    };
    EXPECT_FALSE(rsa_private_key::parse(build_private_modulus(modulus.sub(bigint(1))).view()).has_value());
    EXPECT_FALSE(rsa_private_key::parse(build_private_modulus(bigint(0)).view()).has_value());
    {
        const byte_vector digest = digest_of(message);
        const optional<rsa_public_key> key = load_public_key();
        ASSERT_TRUE(key.has_value());
        EXPECT_FALSE(key->verify_pkcs1(static_cast<digest_algorithm>(99), digest.view(),
                                       decode(pkcs1_signature_hex).view()));
    }
    {
        const byte_vector digest = digest_of(message);
        const optional<rsa_public_key> key = load_public_key();
        ASSERT_TRUE(key.has_value());
        const byte_vector empty_digest_info = empty_sequence;
        const byte_vector signature = raw_sign_encoded(pkcs1_encoded_block(empty_digest_info));
        EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()));
        const byte_vector primitive_digest_info = make_tlv(0x10, byte_vector());
        const byte_vector primitive_signature = raw_sign_encoded(pkcs1_encoded_block(primitive_digest_info));
        EXPECT_FALSE(key->verify_pkcs1(digest_algorithm::sha256, digest.view(), primitive_signature.view()));
    }
    {
        byte_vector alg_content;
        append_all(alg_content, make_tlv(0x06, rsa_oid_content()));
        append_all(alg_content, make_tlv(0x05, byte_vector()));
        for (size_t i = 0; i < 140; ++i) {
            alg_content.push_back(0x00);
        }
        EXPECT_FALSE(rsa_public_key::parse(build_spki(make_tlv(0x30, alg_content), valid_bits).view()).has_value());
    }
}

TEST(RsaPssVerifyTest, RejectsEncodingWithExtraTopBit) {
    const byte_vector modulus_bytes(128, 0xFF);
    const bigint modulus = bigint::from_bytes(modulus_bytes.view());
    const bigint exponent(3);
    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(modulus);
    writer.write_integer(exponent);
    writer.end_sequence();
    const byte_vector der = writer.finish();
    const optional<rsa_public_key> key = rsa_public_key::parse(der.view());
    ASSERT_TRUE(key.has_value());
    const bigint signature_value = bigint(1).shl(341);
    const byte_vector signature = signature_value.to_bytes(128);
    const byte_vector digest = digest_of(message);
    EXPECT_FALSE(key->verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 32));
}

TEST(RsaParseTest, AcceptsMaximumLengthPrivateCoefficient) {
    const byte_vector modulus_bytes(128, 0xFF);
    const bigint modulus = bigint::from_bytes(modulus_bytes.view());
    auto make_private = [&modulus](const byte_vector& coefficient_integer) {
        return make_sequence({integer_der(bigint(0)), integer_der(modulus), integer_der(bigint(65537)),
                              integer_der(bigint(1)), integer_der(bigint(0)), integer_der(bigint(0)),
                              integer_der(bigint(0)), integer_der(bigint(0)), coefficient_integer});
    };
    const byte_vector maximum_coefficient(2048, 0x01);
    const optional<rsa_private_key> accepted =
            rsa_private_key::parse(make_private(raw_integer(maximum_coefficient)).view());
    ASSERT_TRUE(accepted.has_value());
    EXPECT_TRUE(accepted->is_valid());
    const byte_vector oversized_coefficient(2049, 0x01);
    EXPECT_FALSE(rsa_private_key::parse(make_private(raw_integer(oversized_coefficient)).view()).has_value());
}

TEST(RsaSignTest, PssSaltUsesRandomBytesAtWordBoundaries) {
    const optional<rsa_private_key> key = load_private_key();
    ASSERT_TRUE(key.has_value());
    const byte_vector digest = digest_of(message);
    const size_t salt_length = 128;
    const byte_vector signature = key->sign_pss(digest_algorithm::sha256, digest.view(), salt_length);
    const raw_private_key_components raw = load_raw_private_key();
    const size_t modulus_bytes = (raw.modulus.bit_length() + 7) / 8;
    ASSERT_EQ(signature.size(), modulus_bytes);
    const bigint encoded_value = bigint::from_bytes(signature.view()).mod_exp_public(bigint(65537), raw.modulus);
    const byte_vector encoded = encoded_value.to_bytes(modulus_bytes);
    const size_t hash_length = 32;
    const size_t db_length = modulus_bytes - hash_length - 1;
    byte_vector hash_part;
    for (size_t i = 0; i < hash_length; ++i) {
        hash_part.push_back(encoded[db_length + i]);
    }
    byte_vector db_mask;
    for (uint32_t counter = 0; db_mask.size() < db_length; ++counter) {
        byte_vector input = hash_part;
        input.push_back(static_cast<byte_t>((counter >> 24) & 0xFFU));
        input.push_back(static_cast<byte_t>((counter >> 16) & 0xFFU));
        input.push_back(static_cast<byte_t>((counter >> 8) & 0xFFU));
        input.push_back(static_cast<byte_t>(counter & 0xFFU));
        const byte_vector block = SHA256::hash(input.view());
        for (size_t i = 0; i < block.size() && db_mask.size() < db_length; ++i) {
            db_mask.push_back(block[i]);
        }
    }
    byte_vector db(db_length);
    for (size_t i = 0; i < db_length; ++i) {
        db[i] = static_cast<byte_t>(encoded[i] ^ db_mask[i]);
    }
    const size_t padding_length = db_length - salt_length - 1;
    EXPECT_EQ(encoded[modulus_bytes - 1], 0xBC);
    EXPECT_EQ(db[padding_length], 0x01);
    bool any_nonzero = false;
    for (size_t i = padding_length + 1 + 8; i < db_length; i += 9) {
        if (db[i] != 0) {
            any_nonzero = true;
            break;
        }
    }
    EXPECT_TRUE(any_nonzero);
}
