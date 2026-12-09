#include <NeForce/core/kdf/hkdf.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector hex_bytes(const string_view hex) {
        auto decoded = from_hex(hex);
        return decoded ? move(*decoded) : byte_vector{};
    }

    byte_vector repeat_byte(const size_t count, const byte_t value) {
        byte_vector result;
        result.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            result.push_back(value);
        }
        return result;
    }

    byte_vector make_sequence(const size_t count, const size_t offset = 0) {
        byte_vector result;
        result.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            result.push_back(static_cast<byte_t>(offset + i));
        }
        return result;
    }
} // namespace


TEST(HkdfSha384Test, Rfc5869StyleVector) {
    const byte_vector ikm = from_hex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b").value();
    const byte_vector salt = from_hex("000102030405060708090a0b0c").value();
    const byte_vector info = from_hex("f0f1f2f3f4f5f6f7f8f9").value();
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

TEST(HKDFTest, Rfc5869TestCase1) {
    const byte_vector ikm = repeat_byte(22, 0x0b);
    const byte_vector salt = make_sequence(13, 0x00);
    const byte_vector info = make_sequence(10, 0xf0);

    const byte_vector prk = HKDF::extract(salt.view(), ikm.view());
    EXPECT_EQ(prk, hex_bytes("077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5"));

    const byte_vector okm = HKDF::expand(prk.view(), info.view(), 42);
    EXPECT_EQ(okm, hex_bytes("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
                             "34007208d5b887185865"));

    EXPECT_EQ(HKDF::derive(ikm.view(), salt.view(), info.view(), 42), okm);
    EXPECT_EQ(hkdf_sha256(ikm.view(), salt.view(), info.view(), 42), okm);
}

TEST(HKDFTest, Rfc5869TestCase2) {
    const byte_vector ikm = make_sequence(80, 0x00);
    const byte_vector salt = make_sequence(80, 0x60);
    const byte_vector info = make_sequence(80, 0xb0);

    const byte_vector prk = HKDF::extract(salt.view(), ikm.view());
    EXPECT_EQ(prk, hex_bytes("06a6b88c5853361a06104c9ceb35b45cef760014904671014a193f40c15fc244"));

    const byte_vector okm = HKDF::derive(ikm.view(), salt.view(), info.view(), 82);
    EXPECT_EQ(okm, hex_bytes("b11e398dc80327a1c8e7f78c596a49344f012eda2d4efad8a050cc4c19afa97c"
                             "59045a99cac7827271cb41c65e590e09da3275600c2f09b8367793a9aca3db71"
                             "cc30c58179ec3e87c14c01d5c1f3434f1d87"));
}

TEST(HKDFTest, Rfc5869TestCase3EmptySaltAndInfo) {
    const byte_vector ikm = repeat_byte(22, 0x0b);

    const byte_vector prk = HKDF::extract(const_byte_view{}, ikm.view());
    EXPECT_EQ(prk, hex_bytes("19ef24a32c717b167f33a91d6f648bdf96596776afdb6377ac434c1c293ccb04"));

    const byte_vector okm = HKDF::derive(ikm.view(), const_byte_view{}, const_byte_view{}, 42);
    EXPECT_EQ(okm, hex_bytes("8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d"
                             "9d201395faa4b61a96c8"));
}

TEST(HKDFTest, EmptySaltEqualsZeroSalt) {
    const byte_vector ikm = repeat_byte(32, 0x01);
    const byte_vector zero_salt = repeat_byte(32, 0x00);
    EXPECT_EQ(HKDF::extract(const_byte_view{}, ikm.view()), HKDF::extract(zero_salt.view(), ikm.view()));
}

TEST(HKDFTest, Sha512KnownVector) {
    const byte_vector ikm = repeat_byte(22, 0x0b);
    const byte_vector salt = make_sequence(13, 0x00);
    const byte_vector info = make_sequence(10, 0xf0);

    const byte_vector prk = HKDF_SHA512::extract(salt.view(), ikm.view());
    EXPECT_EQ(prk, hex_bytes("665799823737ded04a88e47e54a5890bb2c3d247c7a4254a8e61350723590a26"
                             "c36238127d8661b88cf80ef802d57e2f7cebcf1e00e083848be19929c61b4237"));

    const byte_vector okm = HKDF_SHA512::derive(ikm.view(), salt.view(), info.view(), 82);
    EXPECT_EQ(okm, hex_bytes("832390086cda71fb47625bb5ceb168e4c8e26a1a16ed34d9fc7fe92c14815793"
                             "38da362cb8d9f925d7cbcce0dff7098769cf15959867d571c1715450cb530137"
                             "be3fb62f3cf32b84feba8f1eb1b563e20d97"));
    EXPECT_EQ(hkdf_sha512(ikm.view(), salt.view(), info.view(), 82), okm);
}

TEST(HKDFTest, ZeroLengthReturnsEmpty) {
    const byte_vector ikm = repeat_byte(16, 0x02);
    const byte_vector prk = HKDF::extract(const_byte_view{}, ikm.view());
    EXPECT_TRUE(HKDF::expand(prk.view(), const_byte_view{}, 0).empty());
    EXPECT_TRUE(HKDF::derive(ikm.view(), const_byte_view{}, const_byte_view{}, 0).empty());
}

TEST(HKDFTest, OutputLongerThanDigest) {
    const byte_vector ikm = repeat_byte(16, 0x03);
    const byte_vector okm = HKDF::derive(ikm.view(), const_byte_view{}, const_byte_view{}, 100);
    ASSERT_EQ(okm.size(), static_cast<size_t>(100));
    EXPECT_EQ(HKDF::derive(ikm.view(), const_byte_view{}, const_byte_view{}, 100), okm);
}

TEST(HKDFTest, Sha256LengthLimitThrows) {
    const byte_vector ikm = repeat_byte(16, 0x04);
    const byte_vector prk = HKDF::extract(const_byte_view{}, ikm.view());
    EXPECT_EQ(HKDF::expand(prk.view(), const_byte_view{}, 255 * 32).size(), static_cast<size_t>(255 * 32));
    EXPECT_THROW(HKDF::expand(prk.view(), const_byte_view{}, 255 * 32 + 1), value_exception);
}

TEST(HKDFTest, Sha512LengthLimitThrows) {
    const byte_vector ikm = repeat_byte(16, 0x05);
    const byte_vector prk = HKDF_SHA512::extract(const_byte_view{}, ikm.view());
    EXPECT_THROW(HKDF_SHA512::expand(prk.view(), const_byte_view{}, 255 * 64 + 1), value_exception);
}
