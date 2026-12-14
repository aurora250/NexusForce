#include <NeForce/core/string/string_view.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreStringViewTest, GetlineAliasesStorageAndResetsOutputAtEnd) {
    char text[] = "a;;c;";
    const string_view records(text, 5);
    string_view line;
    size_t cursor = 0;
    ASSERT_TRUE(getline(records, cursor, line, ';'));
    ASSERT_EQ(line.data(), text);
    text[0] = 'z';
    EXPECT_EQ(line, "z");
    ASSERT_TRUE(getline(records, cursor, line, ';'));
    EXPECT_TRUE(line.empty());
    ASSERT_TRUE(getline(records, cursor, line, ';'));
    EXPECT_EQ(line, "c");
    EXPECT_EQ(cursor, records.size());
    EXPECT_FALSE(getline(records, cursor, line, ';'));
    EXPECT_TRUE(line.empty());
}

TEST(CoreStringViewTest, PredicateAndByteViewRespectExplicitLength) {
    const char input[] = {'a', '\0', 'b', '|', 'x', '!'};
    const string_view view(input, 5);
    string_view part;
    size_t cursor = 0;
    const auto delimiter = [](char c) { return c == '|'; };
    ASSERT_TRUE(getline(view, cursor, part, delimiter));
    ASSERT_EQ(part.size(), 3u);
    EXPECT_EQ(part[1], '\0');
    ASSERT_TRUE(getline(view, cursor, part, delimiter));
    EXPECT_EQ(part, "x");
    EXPECT_FALSE(getline(view, cursor, part, delimiter));
    const auto bytes = bytes_of(view);
    ASSERT_EQ(bytes.size(), 5u);
    EXPECT_EQ(bytes[1], byte_t{0});
    EXPECT_EQ(bytes[4], static_cast<byte_t>('x'));
}
