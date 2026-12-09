#include <NeForce/core/string/string_builder.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class StringBuilderTest : public ::testing::Test {};

TEST_F(StringBuilderTest, Empty) {
    string_builder sb;
    EXPECT_TRUE(sb.empty());
    EXPECT_EQ(sb.size(), 0u);
    EXPECT_EQ(sb.build(), "");
}

TEST_F(StringBuilderTest, AppendStringView) {
    string_builder sb;
    sb.append(string_view("hello"));
    EXPECT_EQ(sb.size(), 5u);
    EXPECT_FALSE(sb.empty());
    EXPECT_EQ(sb.build(), "hello");
}

TEST_F(StringBuilderTest, AppendString) {
    string_builder sb;
    string s = "world";
    sb.append(s);
    EXPECT_EQ(sb.build(), "world");
}

TEST_F(StringBuilderTest, AppendCharPtr) {
    string_builder sb;
    sb.append("test");
    EXPECT_EQ(sb.build(), "test");
}

TEST_F(StringBuilderTest, AppendChar) {
    string_builder sb;
    sb.append('X');
    EXPECT_EQ(sb.size(), 1u);
    EXPECT_EQ(sb.build(), "X");
}

TEST_F(StringBuilderTest, AppendMultipleTypes) {
    string_builder sb;
    sb.append("Hello, ");
    sb.append(string_view("this is "));
    string s = "a test";
    sb.append(s);
    sb.append('.');
    EXPECT_EQ(sb.build(), "Hello, this is a test.");
}

TEST_F(StringBuilderTest, BuildEmpty) {
    string_builder sb;
    string result = sb.build();
    EXPECT_TRUE(result.empty());
}

TEST_F(StringBuilderTest, ImplicitConversion) {
    string_builder sb;
    sb.append("test");
    string result = sb;
    EXPECT_EQ(result, "test");
}

TEST_F(StringBuilderTest, SizeTracking) {
    string_builder sb;
    sb.append("abc");
    EXPECT_EQ(sb.size(), 3u);
    sb.append("def");
    EXPECT_EQ(sb.size(), 6u);
    sb.append('!');
    EXPECT_EQ(sb.size(), 7u);
}

TEST_F(StringBuilderTest, Clear) {
    string_builder sb;
    sb.append("first");
    sb.clear();
    EXPECT_TRUE(sb.empty());
    EXPECT_EQ(sb.size(), 0u);
    sb.append("second");
    EXPECT_EQ(sb.build(), "second");
}

TEST_F(StringBuilderTest, ReservePieces) {
    string_builder sb;
    sb.reserve_pieces(100);
    for (int i = 0; i < 100; ++i) {
        sb.append('.');
    }
    EXPECT_EQ(sb.size(), 100u);
}

TEST_F(StringBuilderTest, BuildWithReserveOutput) {
    string_builder sb;
    sb.reserve(1000);
    sb.append("short");
    string result = sb.build();
    EXPECT_EQ(result, "short");
}

TEST_F(StringBuilderTest, LargeNumberOfPieces) {
    string_builder sb;
    string expected;
    for (int i = 0; i < 1000; ++i) {
        sb.append("a");
        expected += "a";
    }
    EXPECT_EQ(sb.size(), 1000u);
    EXPECT_EQ(sb.build(), expected);
}

TEST_F(StringBuilderTest, Concatenate) {
    string result = concatenate("Hello, ", string_view("this is "), "a char");
    EXPECT_EQ(result, "Hello, this is a char");
}

TEST_F(StringBuilderTest, ConcatenateWithChar) {
    string result = concatenate("A", "B", "C");
    EXPECT_EQ(result, "ABC");
}

TEST_F(StringBuilderTest, ConcatenateMixed) {
    string s = "world";
    string result = concatenate("hello", string_view(" "), s);
    EXPECT_EQ(result, "hello world");
}
