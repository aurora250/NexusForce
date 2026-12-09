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
