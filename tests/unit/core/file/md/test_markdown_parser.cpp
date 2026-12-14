#include <NeForce/core/file/md/markdown_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreMarkdownParserTest, EmptyAndWhitespaceOnlyYieldNoBlocks) {
    for (const auto* input: {"", "\n", "  \r\n\r\n  "}) {
        SCOPED_TRACE(input);
        markdown_parser parser(input);
        EXPECT_TRUE(parser.parse().blocks.empty());
    }
}

TEST(CoreMarkdownParserTest, OptionsCanDisableSetextHeading) {
    constexpr auto* input = "Title\r\n=====\r\n";
    auto enabled = markdown_parser(input).parse();
    ASSERT_EQ(enabled.blocks.size(), 1u);
    EXPECT_EQ(enabled.blocks[0].kind, md_block_kind::heading);
    markdown_parser parser(input);
    auto settings = parser.options();
    settings.setext_headings = false;
    EXPECT_EQ(&parser.set_options(settings), &parser);
    auto disabled = parser.parse();
    ASSERT_EQ(disabled.blocks.size(), 1u);
    EXPECT_EQ(disabled.blocks[0].kind, md_block_kind::paragraph);
}

TEST(CoreMarkdownParserTest, InlineParserPreservesUnterminatedMarkupAsText) {
    markdown_parser parser("one *unclosed");
    const auto nodes = parser.parse_inline();
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].kind, md_inline_kind::text);
}
