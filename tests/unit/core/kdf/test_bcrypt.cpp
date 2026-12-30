#include <NeForce/core/kdf/bcrypt.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(BcryptTest, KnownVectorPassword) {
    const byte_t salt[] = {0x3f, 0xfb, 0x2a, 0xfb, 0x03, 0x50, 0x91, 0xe9,
                           0xa2, 0xcf, 0x86, 0xce, 0x4d, 0xba, 0x8e, 0xd2};
    EXPECT_EQ(bcrypt::hash(string_view{"password"}, const_byte_view{salt, 16}, 10),
              "$2b$10$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq");
}

TEST(BcryptTest, KnownVectorAbc) {
    const byte_t salt[] = {0x71, 0xd7, 0x9f, 0x82, 0x18, 0xa3, 0x92, 0x59,
                           0xa7, 0xa2, 0x9a, 0xab, 0xb2, 0xdb, 0xaf, 0xc3};
    EXPECT_EQ(bcrypt::hash(string_view{"abc"}, const_byte_view{salt, 16}, 4),
              "$2b$04$abcdefghijklmnopqrstuuCi15uRb1eH7NAlJ/TgeJertyknQpYn2");
}

TEST(BcryptTest, VerifyKnownVectors) {
    EXPECT_TRUE(bcrypt::verify(string_view{"password"},
                               string_view{"$2b$10$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq"}));
    EXPECT_FALSE(bcrypt::verify(string_view{"Password"},
                                string_view{"$2b$10$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq"}));
    EXPECT_TRUE(bcrypt::verify(string_view{"password"},
                               string_view{"$2a$10$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq"}));
    EXPECT_TRUE(bcrypt::verify(string_view{"password"},
                               string_view{"$2y$10$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq"}));
}

TEST(BcryptTest, RandomSaltRoundTrip) {
    const string hashed = bcrypt::hash(string_view{"correct horse battery staple"}, 4);
    EXPECT_EQ(hashed.size(), static_cast<size_t>(60));
    EXPECT_TRUE(bcrypt::verify(string_view{"correct horse battery staple"}, hashed.view()));
    EXPECT_FALSE(bcrypt::verify(string_view{"wrong password"}, hashed.view()));

    const string second = bcrypt::hash(string_view{"correct horse battery staple"}, 4);
    EXPECT_NE(hashed, second);
}

TEST(BcryptTest, InvalidParameters) {
    EXPECT_THROW(bcrypt::hash(string_view{"x"}, 3), value_exception);
    EXPECT_THROW(bcrypt::hash(string_view{"x"}, 32), value_exception);
    const byte_t short_salt[15] = {};
    EXPECT_THROW(bcrypt::hash(string_view{"x"}, const_byte_view{short_salt, 15}, 4), value_exception);
}

TEST(BcryptTest, InvalidHashIsRejected) {
    EXPECT_FALSE(bcrypt::verify(string_view{"x"}, string_view{"not-a-hash"}));
    EXPECT_FALSE(bcrypt::is_valid_hash(string_view{"not-a-hash"}));
    EXPECT_FALSE(bcrypt::is_valid_hash(string_view{"$2b$03$abcdefghijklmnopqrstuuCi15uRb1eH7NAlJ/TgeJertyknQpYn2"}));
    EXPECT_TRUE(bcrypt::is_valid_hash(string_view{"$2b$10$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq"}));
}

TEST(BcryptTest, LongPasswordTruncatedAt72Bytes) {
    const byte_t salt[16] = {};
    string password72;
    for (size_t i = 0; i < 72; ++i) {
        password72.push_back('a');
    }
    string password73 = password72;
    password73.push_back('b');
    EXPECT_EQ(bcrypt::hash(password72.view(), const_byte_view{salt, 16}, 4),
              bcrypt::hash(password73.view(), const_byte_view{salt, 16}, 4));
}

TEST(BcryptTest, VerifyRespectsCostLimit) {
    const string_view hash = "$2b$10$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq";
    EXPECT_TRUE(bcrypt::verify(string_view{"password"}, hash, 10));
    EXPECT_FALSE(bcrypt::verify(string_view{"password"}, hash, 9));
    EXPECT_FALSE(bcrypt::verify(string_view{"Password"}, hash, 10));
    EXPECT_THROW(static_cast<void>(bcrypt::verify(string_view{"password"}, hash, 3)), value_exception);
    EXPECT_THROW(static_cast<void>(bcrypt::verify(string_view{"password"}, hash, 32)), value_exception);
}

TEST(BcryptTest, VerifyRejectsCostAboveDefaultLimitWithoutHashing) {
    const string synthetic = "$2b$17$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq";
    EXPECT_TRUE(bcrypt::is_valid_hash(synthetic.view()));
    EXPECT_FALSE(bcrypt::verify(string_view{"password"}, synthetic.view()));
    EXPECT_FALSE(bcrypt::verify(string_view{"password"}, synthetic.view(), 16));
}

TEST(BcryptTest, RejectsMalformedHashPrefixVariantAndCost) {
    const string valid = "$2b$10$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq";
    const auto reject = [](const string& hash) {
        EXPECT_FALSE(bcrypt::is_valid_hash(hash.view()));
        EXPECT_FALSE(bcrypt::verify(string_view{"password"}, hash.view()));
    };

    for (const size_t index:
         {static_cast<size_t>(0), static_cast<size_t>(1), static_cast<size_t>(3), static_cast<size_t>(6)}) {
        string malformed = valid;
        malformed[index] = '!';
        reject(malformed);
    }

    {
        string malformed = valid;
        malformed[2] = 'c';
        reject(malformed);
    }
    for (const size_t index: {static_cast<size_t>(4), static_cast<size_t>(5)}) {
        for (const char value: {':', '/'}) {
            string malformed = valid;
            malformed[index] = value;
            reject(malformed);
        }
    }
    for (const string& cost: {string("03"), string("32")}) {
        string malformed = valid;
        malformed[4] = cost[0];
        malformed[5] = cost[1];
        reject(malformed);
    }
}

TEST(BcryptTest, RejectsInvalidSaltAlphabetCharacters) {
    const string valid = "$2b$04$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq";
    const size_t positions[] = {10, 11, 12, 13, 14, 15, 16, 17, 18, 19};
    const char invalid[] = {'~', ':', '!', '~', ':', '!', '~', ':', '!', '~'};
    for (size_t i = 0; i < sizeof(positions) / sizeof(positions[0]); ++i) {
        string malformed = valid;
        malformed[positions[i]] = invalid[i];
        EXPECT_FALSE(bcrypt::is_valid_hash(malformed.view())) << positions[i];
        EXPECT_FALSE(bcrypt::verify(string_view{"password"}, malformed.view())) << positions[i];
    }
}

TEST(BcryptTest, AcceptsCostBoundaryValues) {
    const string_view cost19 = "$2b$19$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq";
    const string_view cost29 = "$2b$29$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq";
    const string_view cost31 = "$2b$31$N9qo8uLOickgx2ZMRZoMye8fOsiTWZqYtkxvXkKm8BMzjT7t/vIdq";
    EXPECT_TRUE(bcrypt::is_valid_hash(cost19));
    EXPECT_TRUE(bcrypt::is_valid_hash(cost29));
    EXPECT_TRUE(bcrypt::is_valid_hash(cost31));
}

TEST(BcryptTest, VerifyAcceptsMaxCostBoundaries) {
    const string_view hash = "$2b$04$abcdefghijklmnopqrstuuCi15uRb1eH7NAlJ/TgeJertyknQpYn2";
    EXPECT_TRUE(bcrypt::verify(string_view{"abc"}, hash, 4));
    EXPECT_TRUE(bcrypt::verify(string_view{"abc"}, hash, 31));
}
