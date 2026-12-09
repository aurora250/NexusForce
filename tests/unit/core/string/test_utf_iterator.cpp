#include <NeForce/core/string/utf_iterator.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class UTF8IteratorTest : public ::testing::Test {};

TEST_F(UTF8IteratorTest, EmptyRange) {
    size_t count = 0;
    for (codepoint cp: utf8_range("")) {
        ignore = cp;
        ++count;
    }
    EXPECT_EQ(count, 0u);
}

TEST_F(UTF8IteratorTest, AsciiOnly) {
    vector<uint32_t> values;
    for (codepoint cp: utf8_range("ABC")) {
        values.push_back(cp.value());
    }
    ASSERT_EQ(values.size(), 3u);
    EXPECT_EQ(values[0], 0x41u);
    EXPECT_EQ(values[1], 0x42u);
    EXPECT_EQ(values[2], 0x43u);
}

TEST_F(UTF8IteratorTest, CJKCharacters) {
    string_view sv("\xE4\xB8\x96\xE7\x95\x8C");
    vector<uint32_t> values;
    for (codepoint cp: utf8_range(sv)) {
        values.push_back(cp.value());
    }
    ASSERT_EQ(values.size(), 2u);
    EXPECT_EQ(values[0], 0x4E16u);
    EXPECT_EQ(values[1], 0x754Cu);
}

TEST_F(UTF8IteratorTest, MixedAsciiAndMultiByte) {
    string hello_world = "Hello \xE4\xB8\x96\xE7\x95\x8C";
    vector<uint32_t> values;
    for (codepoint cp: utf8_range(hello_world.view())) {
        values.push_back(cp.value());
    }
    ASSERT_EQ(values.size(), 8u);
    EXPECT_EQ(values[0], 0x48u);
    EXPECT_EQ(values[5], 0x20u);
    EXPECT_EQ(values[6], 0x4E16u);
    EXPECT_EQ(values[7], 0x754Cu);
}

TEST_F(UTF8IteratorTest, InvalidSequenceYieldsReplacement) {
    const byte_t data[] = {0xFF, 0x41};
    size_t count = 0;
    for (codepoint cp: utf8_range(data, 2)) {
        if (count == 0) {
            EXPECT_TRUE(cp.is_replacement());
        } else {
            EXPECT_EQ(cp.value(), 0x41u);
        }
        ++count;
    }
    EXPECT_EQ(count, 2u);
}

TEST_F(UTF8IteratorTest, TruncatedSequence) {
    const byte_t data[] = {0xE2, 0x82};
    size_t count = 0;
    for (codepoint cp: utf8_range(data, 2)) {
        EXPECT_TRUE(cp.is_replacement());
        ++count;
    }
    EXPECT_EQ(count, 2u);
}

TEST_F(UTF8IteratorTest, IteratorComparison) {
    auto range = utf8_range("AB");
    auto it = range.begin();
    auto end = range.end();
    EXPECT_NE(it, end);
    ++it;
    EXPECT_NE(it, end);
    ++it;
    EXPECT_EQ(it, end);
}

TEST_F(UTF8IteratorTest, PostfixIncrement) {
    auto range = utf8_range("AB");
    auto it = range.begin();
    auto prev = it++;
    EXPECT_EQ(prev->value(), 0x41u);
    EXPECT_EQ(it->value(), 0x42u);
}

TEST_F(UTF8IteratorTest, ArrowOperator) {
    auto range = utf8_range("X");
    auto it = range.begin();
    EXPECT_EQ(it->value(), 0x58u);
    EXPECT_TRUE(it->is_ascii());
}
