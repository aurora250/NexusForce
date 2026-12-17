#include <NeForce/tui/dom/paragraph.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiParagraphTest, WrapsByDisplayWidthForWideCharacters) {
    const element el = paragraph(string("中文测试内容"), 4);

    ASSERT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[0].text(), "中文");
    EXPECT_EQ(el.children()[1].text(), "测试");
    EXPECT_EQ(el.children()[2].text(), "内容");
}

TEST(TuiParagraphTest, BreaksOverlongWordAcrossLines) {
    const element el = paragraph(string("abcdefghij"), 4);

    ASSERT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[0].text(), "abcd");
    EXPECT_EQ(el.children()[1].text(), "efgh");
    EXPECT_EQ(el.children()[2].text(), "ij  ");
}

TEST(TuiParagraphTest, KeepsExplicitNewlines) {
    const element el = paragraph(string("ab\ncd"), 0);

    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), "ab");
    EXPECT_EQ(el.children()[1].text(), "cd");
}

TEST(TuiParagraphTest, BasicWrapping) {
    auto p = paragraph("hello world", 5);
    EXPECT_EQ(p.kind(), element::kind::vbox);
    EXPECT_GE(p.children().size(), 1u);
}

TEST(TuiParagraphTest, NoWrapWhenShorter) {
    auto p = paragraph("hi", 20);
    EXPECT_EQ(p.children().size(), 1u);
}

TEST(TuiParagraphTest, EmptyContentProducesPaddedLine) {
    const element el = paragraph(string(), 5);
    ASSERT_EQ(el.children().size(), 1U);
    EXPECT_EQ(el.children()[0].text(), "     ");
    const element raw = paragraph(string(), 0);
    ASSERT_EQ(raw.children().size(), 1U);
    EXPECT_EQ(raw.children()[0].text(), "");
}

TEST(TuiParagraphTest, MaxWidthZeroSplitsHardNewlinesIncludingTrailing) {
    const element el = paragraph(string("a\n\nb\n"), 0);
    ASSERT_EQ(el.children().size(), 4U);
    EXPECT_EQ(el.children()[0].text(), "a");
    EXPECT_EQ(el.children()[1].text(), "");
    EXPECT_EQ(el.children()[2].text(), "b");
    EXPECT_EQ(el.children()[3].text(), "");
}

TEST(TuiParagraphTest, SkipsLeadingSpacesAndWrapsWords) {
    const element el = paragraph(string("   hello world"), 5);
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), "hello");
    EXPECT_EQ(el.children()[1].text(), "world");

    const element blank = paragraph(string("   "), 4);
    ASSERT_EQ(blank.children().size(), 1U);
    EXPECT_EQ(blank.children()[0].text(), "    ");
}

TEST(TuiParagraphTest, NewlineFlushesCurrentLineAndSpacing) {
    const element el = paragraph(string("ab\ncd ef"), 2);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[0].text(), "ab");
    EXPECT_EQ(el.children()[1].text(), "cd");
    EXPECT_EQ(el.children()[2].text(), "ef");
}

TEST(TuiParagraphTest, AlignCenterAndRightPadLines) {
    const element center = paragraph_align_center(string("hi"), 6);
    ASSERT_EQ(center.children().size(), 1U);
    EXPECT_EQ(center.children()[0].text(), "  hi  ");
    const element right = paragraph_align_right(string("hi"), 6);
    ASSERT_EQ(right.children().size(), 1U);
    EXPECT_EQ(right.children()[0].text(), "    hi");
    const element exact = paragraph_align_center(string("hello"), 5);
    EXPECT_EQ(exact.children()[0].text(), "hello");
    const element no_pad = paragraph_align_right(string("hi"), 0);
    EXPECT_EQ(no_pad.children()[0].text(), "hi");
}

TEST(TuiParagraphTest, WideCharactersAndEmojiWrapByDisplayWidth) {
    const element wide = paragraph(string("\xe4\xb8\xad\xe6\x96\x87\xe6\xb5\x8b\xe8\xaf\x95"), 2);
    ASSERT_EQ(wide.children().size(), 4U);
    EXPECT_EQ(wide.children()[0].text(), "\xe4\xb8\xad");
    EXPECT_EQ(wide.children()[3].text(), "\xe8\xaf\x95");
    const element emoji = paragraph(string("\xf0\x9f\x98\x80\xf0\x9f\x98\x80"), 4);
    ASSERT_EQ(emoji.children().size(), 1U);
    EXPECT_EQ(emoji.children()[0].text(), "\xf0\x9f\x98\x80\xf0\x9f\x98\x80");
}
