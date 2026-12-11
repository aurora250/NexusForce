#include <NeForce/core/kdf/bcrypt.hpp>
#include <NeForce/core/kdf/hkdf.hpp>
#include "../../../helper/vector_fixture.hpp"
using namespace neforce;

namespace {
    enum class hkdf_variant {
        sha256,
        sha384,
        sha512
    };

    hkdf_variant variant_of(const string& algo) {
        if (algo == "hkdf_sha256") {
            return hkdf_variant::sha256;
        }
        if (algo == "hkdf_sha384") {
            return hkdf_variant::sha384;
        }
        if (algo == "hkdf_sha512") {
            return hkdf_variant::sha512;
        }
        throw value_exception(("unknown HKDF variant: " + algo).data());
    }

    byte_vector hkdf_extract(const hkdf_variant variant, const byte_vector& salt, const byte_vector& ikm) {
        switch (variant) {
            case hkdf_variant::sha256:
                return HKDF::extract(salt.view(), ikm.view());
            case hkdf_variant::sha384:
                return HKDF_SHA384::extract(salt.view(), ikm.view());
            case hkdf_variant::sha512:
                return HKDF_SHA512::extract(salt.view(), ikm.view());
        }
        throw value_exception("unreachable");
    }

    byte_vector hkdf_expand(const hkdf_variant variant, const byte_vector& prk, const byte_vector& info,
                            const size_t length) {
        switch (variant) {
            case hkdf_variant::sha256:
                return HKDF::expand(prk.view(), info.view(), length);
            case hkdf_variant::sha384:
                return HKDF_SHA384::expand(prk.view(), info.view(), length);
            case hkdf_variant::sha512:
                return HKDF_SHA512::expand(prk.view(), info.view(), length);
        }
        throw value_exception("unreachable");
    }

    byte_vector hkdf_derive(const hkdf_variant variant, const byte_vector& ikm, const byte_vector& salt,
                            const byte_vector& info, const size_t length) {
        switch (variant) {
            case hkdf_variant::sha256:
                return HKDF::derive(ikm.view(), salt.view(), info.view(), length);
            case hkdf_variant::sha384:
                return HKDF_SHA384::derive(ikm.view(), salt.view(), info.view(), length);
            case hkdf_variant::sha512:
                return HKDF_SHA512::derive(ikm.view(), salt.view(), info.view(), length);
        }
        throw value_exception("unreachable");
    }

    size_t hash_length(const hkdf_variant variant) {
        switch (variant) {
            case hkdf_variant::sha256:
                return 32;
            case hkdf_variant::sha384:
                return 48;
            case hkdf_variant::sha512:
                return 64;
        }
        return 0;
    }
} // namespace


TEST(KdfDifferential, HkdfReferenceVectors) {
    const test::fixture vectors("kdf/kdf_differential.json");
    const json_value& root = vectors.root();
    const json_value& cases = test::member_or_throw(root, "hkdf");
    ASSERT_TRUE(cases.is_array());
    ASSERT_GT(cases.as_array().size(), 40U);

    for (const json_value& c: cases.as_array()) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const hkdf_variant variant = variant_of(test::as_text(test::member_or_throw(c, "algo")));
        const byte_vector ikm = test::bytes_of(test::member_or_throw(c, "ikm"));
        const byte_vector salt = test::bytes_of(test::member_or_throw(c, "salt"));
        const byte_vector info = test::bytes_of(test::member_or_throw(c, "info"));
        const size_t length = static_cast<size_t>(test::as_u64(test::member_or_throw(c, "len")));
        const byte_vector prk = hkdf_extract(variant, salt, ikm);
        test::expect_hex(prk, test::as_text(test::member_or_throw(c, "prk")), id + " prk");
        EXPECT_EQ(prk.size(), hash_length(variant));
        const byte_vector okm = hkdf_expand(variant, prk, info, length);
        test::expect_hex(okm, test::as_text(test::member_or_throw(c, "okm")), id + " okm");
        EXPECT_EQ(okm.size(), length);
        const byte_vector derived = hkdf_derive(variant, ikm, salt, info, length);
        test::expect_bytes(derived, okm, id + " derive");
    }
}

TEST(KdfDifferential, HkdfExpandFromRawPrk) {
    const test::fixture vectors("kdf/kdf_differential.json");
    const json_value& cases = test::member_or_throw(vectors.root(), "hkdf_expand");
    ASSERT_TRUE(cases.is_array());
    ASSERT_GT(cases.as_array().size(), 15U);
    for (const json_value& c: cases.as_array()) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const hkdf_variant variant = variant_of(test::as_text(test::member_or_throw(c, "algo")));
        const byte_vector prk = test::bytes_of(test::member_or_throw(c, "prk"));
        const byte_vector info = test::bytes_of(test::member_or_throw(c, "info"));
        const size_t length = static_cast<size_t>(test::as_u64(test::member_or_throw(c, "len")));
        const byte_vector okm = hkdf_expand(variant, prk, info, length);
        test::expect_hex(okm, test::as_text(test::member_or_throw(c, "okm")), id);
        EXPECT_EQ(okm.size(), length);
    }
}

TEST(KdfDifferential, HkdfLengthLimits) {
    const byte_vector prk = test::pattern_bytes(0x21, 64);
    const byte_vector info = test::pattern_bytes(0x22, 7);
    EXPECT_THROW(HKDF::expand(prk.view(), info.view(), 255U * 32U + 1U), value_exception);
    EXPECT_THROW(HKDF_SHA384::expand(prk.view(), info.view(), 255U * 48U + 1U), value_exception);
    EXPECT_THROW(HKDF_SHA512::expand(prk.view(), info.view(), 255U * 64U + 1U), value_exception);
    EXPECT_THROW(HKDF::derive(prk.view(), const_byte_view{}, info.view(), 255U * 32U + 1U), value_exception);
    EXPECT_TRUE(HKDF::expand(prk.view(), const_byte_view{}, 0).empty());
    EXPECT_TRUE(HKDF_SHA384::expand(prk.view(), const_byte_view{}, 0).empty());
    EXPECT_TRUE(HKDF_SHA512::expand(prk.view(), const_byte_view{}, 0).empty());
    EXPECT_EQ(HKDF::expand(prk.view(), info.view(), 255U * 32U).size(), 255U * 32U);
    EXPECT_EQ(HKDF_SHA512::expand(prk.view(), info.view(), 255U * 64U).size(), 255U * 64U);
}

TEST(KdfDifferential, HkdfEmptySaltMatchesZeroSalt) {
    const byte_vector ikm = test::pattern_bytes(0x23, 40);
    const byte_vector zeros(32, 0);
    test::expect_bytes(HKDF::extract(const_byte_view{}, ikm.view()), HKDF::extract(zeros.view(), ikm.view()),
                       "HKDF empty salt");
}

TEST(KdfDifferential, BcryptReferenceVectors) {
    const test::fixture vectors("kdf/kdf_differential.json");
    const json_value& root = vectors.root();
    const json_value& cases = test::member_or_throw(root, "bcrypt");
    ASSERT_TRUE(cases.is_array());
    ASSERT_GT(cases.as_array().size(), 60U);

    for (const json_value& c: cases.as_array()) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const byte_vector password = test::bytes_of(test::member_or_throw(c, "password"));
        const byte_vector salt = test::bytes_of(test::member_or_throw(c, "salt"));
        const uint32_t cost = static_cast<uint32_t>(test::as_u64(test::member_or_throw(c, "cost")));
        const string expected = test::as_text(test::member_or_throw(c, "hash"));
        const string_view password_view(reinterpret_cast<const char*>(password.data()), password.size());
        const string_view expected_view(expected.data(), expected.size());
        EXPECT_TRUE(bcrypt::is_valid_hash(expected_view));
        EXPECT_TRUE(bcrypt::verify(password_view, expected_view));
        if (password.size() < 72) {
            byte_vector wrong_password = password;
            wrong_password.push_back(static_cast<byte_t>('x'));
            EXPECT_FALSE(bcrypt::verify(
                    string_view(reinterpret_cast<const char*>(wrong_password.data()), wrong_password.size()),
                    expected_view));
        }
        if (expected.rfind("$2b$", 0) == 0) {
            const string computed_hash = bcrypt::hash(password_view, salt.view(), cost);
            const string computed(computed_hash.data(), computed_hash.size());
            EXPECT_EQ(computed, expected);
        }
    }
}

TEST(KdfDifferential, BcryptRejectsIllegalInput) {
    const string password = "password";
    const byte_vector salt = test::pattern_bytes(0x24, 16);
    EXPECT_THROW(bcrypt::hash(string_view(password.data(), password.size()), 3), value_exception);
    EXPECT_THROW(bcrypt::hash(string_view(password.data(), password.size()), 32), value_exception);
    EXPECT_THROW(bcrypt::hash(string_view(password.data(), password.size()), test::pattern_bytes(0x25, 15).view(), 4),
                 value_exception);
    EXPECT_THROW(bcrypt::hash(string_view(password.data(), password.size()), test::pattern_bytes(0x26, 17).view(), 4),
                 value_exception);

    const string valid_hash = bcrypt::hash(string_view(password.data(), password.size()), salt.view(), 4);
    const string valid(valid_hash.data(), valid_hash.size());
    EXPECT_TRUE(bcrypt::is_valid_hash(string_view(valid.data(), valid.size())));
    EXPECT_EQ(valid.size(), 60U);

    const char* malformed[] = {"",
                               "not-a-hash",
                               "$2b$",
                               "$2b$04$",
                               "$2b$04$short",
                               "$2x$04$abcdefghijklmnopqrstuv",
                               "$2b$3$abcdefghijklmnopqrstuv",
                               "$2b$04$abcdefghijklmnopqrstu!",
                               "$2b$04$abcdefghijklmnopqrstuvwxyz"};
    for (const char* text: malformed) {
        SCOPED_TRACE(text);
        const string_view view(text);
        EXPECT_FALSE(bcrypt::is_valid_hash(view));
        EXPECT_FALSE(bcrypt::verify(string_view(password.data(), password.size()), view));
    }
}

TEST(KdfDifferential, BcryptPasswordTruncation) {
    const byte_vector salt = test::pattern_bytes(0x27, 16);
    const byte_vector password72 = test::pattern_bytes(0x28, 72);
    byte_vector password73 = password72;
    password73.push_back(static_cast<byte_t>(0x5A));
    const string_view pw72(reinterpret_cast<const char*>(password72.data()), password72.size());
    const string_view pw73(reinterpret_cast<const char*>(password73.data()), password73.size());
    EXPECT_EQ(bcrypt::hash(pw72, salt.view(), 4), bcrypt::hash(pw73, salt.view(), 4));
    const string hash72_value = bcrypt::hash(pw72, salt.view(), 4);
    const string_view hash72(hash72_value.data(), hash72_value.size());
    EXPECT_TRUE(bcrypt::verify(pw73, hash72));
}
