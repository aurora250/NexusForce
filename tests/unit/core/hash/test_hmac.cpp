#include <NeForce/core/file/file.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    optional<string> read_hmac_vectors() {
        static const path prefixes[] = {path{""}, path{".."}, path{"../.."}, path{"../../.."}};
        for (const path& prefix: prefixes) {
            const path candidate = prefix / "tests/resource/crypto/tsig/hmac_vectors.tsv";
            file input;
            if (!input.open(candidate, false, file_access::read)) {
                continue;
            }
            return input.read_binary();
        }
        return none;
    }

    optional<hmac_algorithm> parse_algorithm_name(const string_view name) noexcept {
        if (name == "md5") {
            return hmac_algorithm::md5;
        }
        if (name == "sha1") {
            return hmac_algorithm::sha1;
        }
        if (name == "sha256") {
            return hmac_algorithm::sha256;
        }
        if (name == "sha384") {
            return hmac_algorithm::sha384;
        }
        if (name == "sha512") {
            return hmac_algorithm::sha512;
        }
        return none;
    }

    byte_vector hex_bytes(const string_view text) { return from_hex(text).value_or(byte_vector{}); }

    struct rfc_hmac_case {
        hmac_algorithm algorithm;
        byte_vector key;
        byte_vector data;
        const char* mac;
    };

    // RFC 2202 (HMAC-MD5, HMAC-SHA-1) and RFC 4231 (HMAC-SHA-256/384/512) test cases.
    vector<rfc_hmac_case> rfc_hmac_cases() {
        const byte_vector hi_there = hex_bytes("4869205468657265");
        const byte_vector jefe_key = hex_bytes("4a656665");
        const byte_vector jefe_data = hex_bytes("7768617420646f2079612077616e7420666f72206e6f7468696e673f");
        const byte_vector long_key_text =
                hex_bytes("54657374205573696e67204c6172676572205468616e20426c6f636b2d53697a65204b6579202d20486173"
                          "68204b6579204669727374");
        const byte_vector long_sentence =
                hex_bytes("5468697320697320612074657374207573696e672061206c6172676572207468616e20626c6f636b2d736"
                          "97a65206b657920616e642061206c6172676572207468616e20626c6f636b2d73697a6520646174612e20"
                          "546865206b6579206e6565647320746f20626520686173686564206265666f7265206265696e67207573"
                          "65642062792074686520484d414320616c676f726974686d2e");
        const byte_vector case4_key = hex_bytes("0102030405060708090a0b0c0d0e0f10111213141516171819");
        const byte_vector dd_50 = byte_vector(50, 0xdd);
        const byte_vector cd_50 = byte_vector(50, 0xcd);
        const byte_vector big_key = byte_vector(131, 0xaa);
        return {
                {hmac_algorithm::md5, byte_vector(16, 0x0b), hi_there, "9294727a3638bb1c13f48ef8158bfc9d"},
                {hmac_algorithm::md5, jefe_key, jefe_data, "750c783e6ab0b503eaa86e310a5db738"},
                {hmac_algorithm::md5, byte_vector(16, 0xaa), dd_50, "56be34521d144c88dbb8c733f0e8b3f6"},
                {hmac_algorithm::sha1, byte_vector(20, 0x0b), hi_there, "b617318655057264e28bc0b6fb378c8ef146be00"},
                {hmac_algorithm::sha1, jefe_key, jefe_data, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79"},
                {hmac_algorithm::sha1, byte_vector(20, 0xaa), dd_50, "125d7342b9ac11cd91a39af48aa17b4f63f175d3"},
                {hmac_algorithm::sha256, byte_vector(20, 0x0b), hi_there,
                 "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"},
                {hmac_algorithm::sha256, jefe_key, jefe_data,
                 "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"},
                {hmac_algorithm::sha256, byte_vector(20, 0xaa), dd_50,
                 "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe"},
                {hmac_algorithm::sha256, case4_key, cd_50,
                 "82558a389a443c0ea4cc819899f2083a85f0faa3e578f8077a2e3ff46729665b"},
                {hmac_algorithm::sha256, big_key, long_key_text,
                 "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"},
                {hmac_algorithm::sha256, big_key, long_sentence,
                 "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2"},
                {hmac_algorithm::sha384, byte_vector(20, 0x0b), hi_there,
                 "afd03944d84895626b0825f4ab46907f15f9dadbe4101ec682aa034c7cebc59c"
                 "faea9ea9076ede7f4af152e8b2fa9cb6"},
                {hmac_algorithm::sha384, jefe_key, jefe_data,
                 "af45d2e376484031617f78d2b58a6b1b9c7ef464f5a01b47e42ec3736322445e"
                 "8e2240ca5e69e2c78b3239ecfab21649"},
                {hmac_algorithm::sha384, byte_vector(20, 0xaa), dd_50,
                 "88062608d3e6ad8a0aa2ace014c8a86f0aa635d947ac9febe83ef4e55966144b"
                 "2a5ab39dc13814b94e3ab6e101a34f27"},
                {hmac_algorithm::sha384, big_key, long_sentence,
                 "6617178e941f020d351e2f254e8fd32c602420feb0b8fb9adccebb82461e99c5"
                 "a678cc31e799176d3860e6110c46523e"},
                {hmac_algorithm::sha512, byte_vector(20, 0x0b), hi_there,
                 "87aa7cdea5ef619d4ff0b4241a1d6cb02379f4e2ce4ec2787ad0b30545e17cde"
                 "daa833b7d6b8a702038b274eaea3f4e4be9d914eeb61f1702e696c203a126854"},
                {hmac_algorithm::sha512, jefe_key, jefe_data,
                 "164b7a7bfcf819e2e395fbe73b56e0a387bd64222e831fd610270cd7ea250554"
                 "9758bf75c05a994a6d034f65f8f0e6fdcaeab1a34d4a6b4b636e070a38bce737"},
                {hmac_algorithm::sha512, byte_vector(20, 0xaa), dd_50,
                 "fa73b0089d56a284efb0f0756c890be9b1b5dbdd8ee81a3655f83e33b2279d39"
                 "bf3e848279a722c806b485a47e67c807b946a337bee8942674278859e13292fb"},
                {hmac_algorithm::sha512, big_key, long_sentence,
                 "e37b6a775dc87dbaa4dfa9f96e5e3ffddebd71f8867289865df5a32d20cdc944"
                 "b6022cac3c4982b10d5eeb55c3e4de15134676fb6de0446065c97440fa8c6a58"},
        };
    }
} // namespace


TEST(HmacTest, Rfc2202AndRfc4231Vectors) {
    for (const rfc_hmac_case& test_case: rfc_hmac_cases()) {
        EXPECT_EQ(to_hex(HMAC::hash(test_case.algorithm, test_case.key.view(), test_case.data.view())), test_case.mac);
    }
}

TEST(HmacTest, OutputLengths) {
    EXPECT_EQ(HMAC::hash(hmac_algorithm::md5, const_byte_view{}, const_byte_view{}).size(), static_cast<size_t>(16));
    EXPECT_EQ(HMAC::hash(hmac_algorithm::sha1, const_byte_view{}, const_byte_view{}).size(), static_cast<size_t>(20));
    EXPECT_EQ(HMAC::hash(hmac_algorithm::sha256, const_byte_view{}, const_byte_view{}).size(), static_cast<size_t>(32));
    EXPECT_EQ(HMAC::hash(hmac_algorithm::sha384, const_byte_view{}, const_byte_view{}).size(), static_cast<size_t>(48));
    EXPECT_EQ(HMAC::hash(hmac_algorithm::sha512, const_byte_view{}, const_byte_view{}).size(), static_cast<size_t>(64));
}

TEST(HmacTest, EmptyKeyMatchesSingleZeroByteKey) {
    const byte_t zero = 0;
    const byte_t data[] = {0x00, 0x7F, 0x80, 0xFF};
    for (const hmac_algorithm algorithm: {hmac_algorithm::md5, hmac_algorithm::sha1, hmac_algorithm::sha256,
                                          hmac_algorithm::sha384, hmac_algorithm::sha512}) {
        EXPECT_EQ(HMAC::hash(algorithm, const_byte_view{}, const_byte_view{data, 4}),
                  HMAC::hash(algorithm, const_byte_view{&zero, 1}, const_byte_view{data, 4}));
        EXPECT_FALSE(HMAC::hash(algorithm, const_byte_view{}, const_byte_view{data, 4}).empty());
    }
}

TEST(HmacTest, EmptyDataIsStable) {
    const byte_t key[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    for (const hmac_algorithm algorithm: {hmac_algorithm::md5, hmac_algorithm::sha1, hmac_algorithm::sha256,
                                          hmac_algorithm::sha384, hmac_algorithm::sha512}) {
        const byte_vector first = HMAC::hash(algorithm, const_byte_view{key, 8}, const_byte_view{});
        EXPECT_EQ(first, HMAC::hash(algorithm, const_byte_view{key, 8}, const_byte_view{}));
        EXPECT_FALSE(first.empty());
    }
}

TEST(HmacTest, OpenSslFixtureVectors) {
    const optional<string> text = read_hmac_vectors();
    ASSERT_TRUE(text.has_value()) << "tests/resource/crypto/tsig/hmac_vectors.tsv not found";
    size_t checked = 0;
    for (const string& raw_line: text->split_line()) {
        if (raw_line.empty() || raw_line[0] == '#') {
            continue;
        }
        const vector<string> fields = raw_line.split(static_cast<char>(9), false);
        ASSERT_EQ(fields.size(), static_cast<size_t>(4)) << raw_line.data();
        const optional<hmac_algorithm> algorithm = parse_algorithm_name(fields[0].view());
        ASSERT_TRUE(algorithm.has_value()) << raw_line.data();
        const optional<byte_vector> key = from_hex(fields[1].view());
        const optional<byte_vector> data = from_hex(fields[2].view());
        ASSERT_TRUE(key.has_value()) << raw_line.data();
        ASSERT_TRUE(data.has_value()) << raw_line.data();
        EXPECT_EQ(to_hex(HMAC::hash(*algorithm, key->view(), data->view())), fields[3]) << raw_line.data();
        ++checked;
    }
    EXPECT_GE(checked, static_cast<size_t>(30));
}
