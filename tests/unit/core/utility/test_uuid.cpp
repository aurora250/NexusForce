#include <NeForce/core/utility/uuid.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(UuidTest, DefaultConstructor_CreatesNilUuid) {
    uuid u;
    EXPECT_EQ(u.version(), 0);
    for (auto b: u.bytes()) {
        EXPECT_EQ(b, 0);
    }
    EXPECT_EQ(u.to_string(), "00000000-0000-0000-0000-000000000000");
}

TEST(UuidTest, ByteArrayConstructor_CopiesCorrectly) {
    const byte_t raw[16] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
                            0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    uuid u{memory_view<const byte_t, 16>(raw)};
    const auto view = u.bytes();
    for (size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(view[i], raw[i]);
    }
}

TEST(UuidTest, StringConstructor_36Chars_Valid) {
    uuid u("00112233-4455-6677-8899-aabbccddeeff");
    EXPECT_EQ(u.to_string(), "00112233-4455-6677-8899-aabbccddeeff");
    EXPECT_EQ(u.bytes()[0], 0x00);
    EXPECT_EQ(u.bytes()[15], 0xFF);
}

TEST(UuidTest, StringConstructor_32Chars_Valid) {
    uuid u("00112233445566778899aabbccddeeff");
    EXPECT_EQ(u.to_string(), "00112233-4455-6677-8899-aabbccddeeff");
}

TEST(UuidTest, StringConstructor_InvalidFormat_Throws) {
    EXPECT_THROW(uuid(""), value_exception);
    EXPECT_THROW(uuid("short"), value_exception);
    EXPECT_THROW(uuid("too-long-string-xxxxxxxxxxxxxx"), value_exception);
    EXPECT_THROW(uuid("gggggggg-gggg-gggg-gggg-gggggggggggg"), value_exception);
    EXPECT_THROW(uuid("00112233-4455-6677-8899-aabbccddeeff00"), value_exception);
    EXPECT_THROW(uuid("00112233-4455-6677-8899-zabbccddeeff"), value_exception);
}

TEST(UuidTest, GenerateV4_SetsVersionAndVariant) {
    uuid u;
    u.generate_v4();
    EXPECT_EQ(u.version(), 4);
    EXPECT_TRUE(u.is_v4());
    EXPECT_FALSE(u.is_v7());
    const auto& b = u.bytes();
    EXPECT_EQ((b[8] >> 6) & 0x3, 0x2);
    EXPECT_NE(u.to_hash(), 0);
}

TEST(UuidTest, GenerateV7_SetsVersionAndVariant) {
    uuid u;
    u.generate_v7();
    EXPECT_EQ(u.version(), 7);
    EXPECT_TRUE(u.is_v7());
    EXPECT_FALSE(u.is_v4());
    const auto& b = u.bytes();
    EXPECT_EQ((b[8] >> 6) & 0x3, 0x2);
}

TEST(UuidTest, GenerateV7_HasValidTimestamp) {
    uuid u;
    u.generate_v7();
    auto ts = u.timestamp_v7();
    ASSERT_TRUE(ts.has_value());
    EXPECT_GT(*ts, 0u);
    uint64_t expected_ts = 0;
    for (int i = 0; i < 6; ++i) {
        expected_ts = (expected_ts << 8) | u.bytes()[i];
    }
    EXPECT_EQ(*ts, expected_ts);
}

TEST(UuidTest, TimestampV7_OnNonV7_ReturnsNull) {
    uuid u;
    u.generate_v4();
    EXPECT_FALSE(u.timestamp_v7().has_value());

    uuid nil;
    EXPECT_FALSE(nil.timestamp_v7().has_value());
}

TEST(UuidTest, TimestampV7DecodesBothBoundariesOfItsFortyEightBitField) {
    const uuid earliest("00000000-0000-7fff-bfff-ffffffffffff");
    const uuid latest("FFFFFFFF-FFFF-7000-8000-000000000000");
    EXPECT_EQ(earliest.timestamp_v7(), optional<uint64_t>(0));
    EXPECT_EQ(latest.timestamp_v7(), optional<uint64_t>(0xFFFFFFFFFFFFULL));
    EXPECT_EQ(latest.to_string(), "ffffffff-ffff-7000-8000-000000000000");
}

TEST(UuidTest, RejectsMisplacedHyphensAndEmbeddedNulAtValidLength) {
    EXPECT_THROW(uuid("0011223-34455-6677-8899-aabbccddeeff"), value_exception);
    const char with_nul[] = "00112233-4455-6677-8899-aabbccdd\0eff";
    ASSERT_EQ(sizeof(with_nul) - 1, 36u);
    EXPECT_THROW((uuid(string_view(with_nul, sizeof(with_nul) - 1))), value_exception);
}

TEST(UuidTest, StaticV4_ReturnsValidV4) {
    uuid u = uuid::v4();
    EXPECT_EQ(u.version(), 4);
    EXPECT_TRUE(u.is_v4());
}

TEST(UuidTest, StaticV7_ReturnsValidV7) {
    uuid u = uuid::v7();
    EXPECT_EQ(u.version(), 7);
    EXPECT_TRUE(u.is_v7());
}

TEST(UuidTest, ToString_FormatCorrect) {
    uuid u("01234567-89ab-cdef-0123-456789abcdef");
    string s = u.to_string();
    EXPECT_EQ(s.length(), 36u);
    EXPECT_EQ(s[8], '-');
    EXPECT_EQ(s[13], '-');
    EXPECT_EQ(s[18], '-');
    EXPECT_EQ(s[23], '-');
    EXPECT_EQ(s, "01234567-89ab-cdef-0123-456789abcdef");
}

TEST(UuidTest, Bytes_ReturnsCorrectView) {
    byte_t raw[16] = {0};
    for (int i = 0; i < 16; ++i) {
        raw[i] = static_cast<byte_t>(i);
    }
    uuid id{memory_view<const byte_t, 16>(raw)};
    auto view = id.bytes();
    ASSERT_EQ(view.size(), 16u);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(view[i], raw[i]);
    }
}

TEST(UuidTest, BeginEnd_IteratesCorrectly) {
    uuid u("00112233-4455-6677-8899-aabbccddeeff");
    size_t count = 0;
    for (auto b: u) {
        (void) b;
        ++count;
    }
    EXPECT_EQ(count, 16u);
    EXPECT_EQ(*u.begin(), *u.bytes().begin());
}

TEST(UuidTest, ToHash_Consistent) {
    uuid u("00112233-4455-6677-8899-aabbccddeeff");
    size_t h1 = u.to_hash();
    size_t h2 = u.to_hash();
    EXPECT_EQ(h1, h2);

    uuid u2("10112233-4455-6677-8899-aabbccddeeff");
    EXPECT_NE(u.to_hash(), u2.to_hash());
}

TEST(UuidTest, UserLiteral_Valid) {
    auto u = "00112233-4455-6677-8899-aabbccddeeff"_uuid;
    EXPECT_EQ(u.to_string(), "00112233-4455-6677-8899-aabbccddeeff");
}

TEST(UuidTest, UserLiteral_Invalid_Throws) { EXPECT_THROW(ignore = "invalid"_uuid, value_exception); }

TEST(UuidTest, Equality_And_Hashing) {
    uuid a("11111111-1111-1111-1111-111111111111");
    uuid b("11111111-1111-1111-1111-111111111111");
    uuid c("22222222-2222-2222-2222-222222222222");

    EXPECT_EQ(a.to_hash(), b.to_hash());
    EXPECT_NE(a.to_hash(), c.to_hash());
    EXPECT_TRUE(equal(a.begin(), a.end(), b.begin()));
    EXPECT_FALSE(equal(a.begin(), a.end(), c.begin()));
}

TEST(UuidTest, CopyAndAssignment) {
    uuid a = uuid::v4();
    uuid b(a);
    EXPECT_EQ(a.to_hash(), b.to_hash());
    EXPECT_EQ(a.to_string(), b.to_string());

    uuid c;
    c = a;
    EXPECT_EQ(a.to_hash(), c.to_hash());
}

TEST(UuidTest, RejectsInvalidCharactersInCompactForm) {
    EXPECT_THROW(uuid("00112233445566778899aabbccddeefg"), value_exception);
}

TEST(UuidTest, CompactByteFormAndEveryHyphenPositionAreValidated) {
    const uuid compact("0123456789ABCDEF");
    EXPECT_EQ(compact.bytes()[0], static_cast<byte_t>('0'));
    EXPECT_EQ(compact.bytes()[15], static_cast<byte_t>('F'));
    EXPECT_THROW(uuid("00112233x4455-6677-8899-aabbccddeeff"), value_exception);
    EXPECT_THROW(uuid("00112233-4455x6677-8899-aabbccddeeff"), value_exception);
    EXPECT_THROW(uuid("00112233-4455-6677x8899-aabbccddeeff"), value_exception);
    EXPECT_THROW(uuid("00112233-4455-6677-8899xaabbccddeeff"), value_exception);
}
