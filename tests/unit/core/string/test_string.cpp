#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreStringTest, GetlineHandlesEmptyLinesAndUnterminatedTail) {
    const string records("\nalpha\n\nomega");
    string line("stale");
    size_t cursor = 0;
    for (const auto* expected: {"", "alpha", "", "omega"}) {
        ASSERT_TRUE(getline(records, cursor, line));
        EXPECT_EQ(line, expected);
    }
    EXPECT_EQ(cursor, records.size());
    EXPECT_FALSE(getline(records, cursor, line));
    EXPECT_TRUE(line.empty());
}

TEST(CoreStringTest, DelimiterPredicateAndByteViewPreserveEmbeddedZero) {
    const string data("a\0b;c", 5);
    string line;
    size_t cursor = 0;
    ASSERT_TRUE(getline(data, cursor, line, [](char c) { return c == ';'; }));
    ASSERT_EQ(line.size(), 3u);
    EXPECT_EQ(line[1], '\0');
    ASSERT_TRUE(getline(data, cursor, line, ';'));
    EXPECT_EQ(line, "c");
    const auto bytes = bytes_of(data);
    ASSERT_EQ(bytes.size(), 5u);
    EXPECT_EQ(bytes[1], byte_t{0});
    EXPECT_EQ(bytes[4], static_cast<byte_t>('c'));
}

TEST(CoreStringTest, AddressStringDistinguishesNullAndHasFixedWidth) {
    int value = 0;
    EXPECT_EQ(address_string(nullptr), "nullptr");
    const auto address = address_string(&value);
    ASSERT_EQ(address.size(), 2u + 2u * sizeof(void*));
    EXPECT_EQ(address[0], '0');
    EXPECT_EQ(address[1], 'x');
    for (size_t i = 2; i < address.size(); ++i) {
        const char c = address[i];
        EXPECT_TRUE((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }
}

TEST(CoreStringTest, EscapeHandlesNamedControlAndUnicodeEscapes) {
    const string input("\"\'\\\b\f\n\r\t\v\x01\x1f", 11);
    const string expected("\\\"\\'\\\\\\b\\f\\n\\r\\t\\v\\u0001\\u001f");
    EXPECT_EQ(escape(input), expected);
    EXPECT_TRUE(escape("").empty());
    const string printable("plain A-Z 0-9! ~");
    EXPECT_EQ(escape(printable), printable);
}

TEST(CoreStringTest, EscapeHandlesLongBlocksWithAndWithoutSpecialBytes) {
    string plain_text(40, 'a');
    EXPECT_EQ(escape(plain_text), plain_text);

    string middle_plain(40, 'a');
    middle_plain[20] = '\"';
    const string middle = escape(middle_plain);
    ASSERT_EQ(middle.size(), 41u);
    EXPECT_EQ(middle.substr(0, 20), "aaaaaaaaaaaaaaaaaaaa"_sv);
    EXPECT_EQ(middle[20], '\\');
    EXPECT_EQ(middle[21], '\"');
    EXPECT_EQ(middle.substr(22, 20), "aaaaaaaaaaaaaaaaaaa"_sv);

    string leading_plain(40, 'b');
    leading_plain[0] = '\n';
    const string leading = escape(leading_plain);
    ASSERT_EQ(leading.size(), 41u);
    EXPECT_EQ(leading[0], '\\');
    EXPECT_EQ(leading[1], 'n');
    EXPECT_EQ(leading.substr(2, 40), "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"_sv);
}
