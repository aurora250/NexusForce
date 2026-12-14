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
