#include <NeForce/core/file/md/markdown_builder.hpp>
#include <NeForce/core/file/md/markdown_parser.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
#include <helper/markdown.hpp>
using namespace test;
using namespace neforce;

TEST(MdValueTest, PlainTextFlattensStructure) {
    const auto document = parse_doc("# T\n\n- a **b**\n");

    ASSERT_EQ(document.blocks.size(), 2U);
    EXPECT_EQ((md_plain_text(document.blocks[0].inlines)), "T");
    EXPECT_EQ((md_plain_text(document.blocks[1].children[0])), "a b\n");
}

TEST(MdValueTest, PlainTextKeepsTableCells) {
    const auto document = parse_doc("| a | b |\n| - | - |\n| 1 | 2 |\n");

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ((md_plain_text(document.blocks[0])), "a\tb\n1\t2\n");
}

TEST(MdValueTest, PlainTextSkipsHtmlBlockAsText) {
    const auto document = parse_doc("<div>\nx\n</div>\n\ntext");

    ASSERT_EQ(document.blocks.size(), 2U);
    EXPECT_EQ((md_plain_text(document.blocks[1])), "text\n");
}

TEST(MdApiTest, ParserClassExposesOptions) {
    markdown_parser parser(string("- item"));
    EXPECT_TRUE(parser.options().task_lists);

    markdown_parser::option opt;
    opt.tables = false;
    parser.set_options(opt);
    EXPECT_FALSE(parser.options().tables);
    EXPECT_EQ(parser.options().task_lists, true);

    const auto document = parser.parse();
    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ(document.blocks[0].kind, md_block_kind::list);
}

TEST(MdApiTest, DocumentSerialisesItself) {
    const auto document = parse_doc("# title\n\n- a");
    const string text = document.to_string();

    EXPECT_NE(text.view().find("# title"_sv), string_view::npos);
    EXPECT_EQ(dump(parse_doc(text.view())), dump(document));
}

TEST(MdApiTest, BuilderAccumulatesBlocksAndReferences) {
    markdown_builder builder;

    EXPECT_TRUE(builder.empty());
    EXPECT_EQ(builder.block_count(), 0U);

    markdown_document references;
    md_reference entry;
    entry.label = "ref";
    entry.destination = "https://example.com";
    entry.title = "Example";
    references.references.push_back(entry);

    builder.reference("ref", "https://example.com", "Example");
    builder.append_inline(markdown_parser(string("[text][ref]")).parse_inline(&references));
    builder.append(parse_doc("- a\n- b").blocks[0]);

    EXPECT_FALSE(builder.empty());
    EXPECT_EQ(builder.block_count(), 2U);
    EXPECT_EQ(builder.document().references.size(), 1U);

    const string text = builder.build();
    EXPECT_NE(text.view().find("[ref]: https://example.com \"Example\""_sv), string_view::npos);

    const auto reparsed = parse_doc(text.view());
    EXPECT_EQ(reparsed.blocks.size(), 2U);
    EXPECT_EQ(reparsed.references.size(), 1U);
    EXPECT_EQ(dump(reparsed.blocks[0].inlines), "link(t(\"text\")->https://example.com \"Example\")");

    builder.clear();
    EXPECT_TRUE(builder.empty());
}

TEST(MdApiTest, BuilderHonoursBulletAndListIndent) {
    const auto document = parse_doc("- a\n  - b");

    markdown_builder::option opt;
    opt.bullet = "* ";
    opt.list_indent = 4;
    const string text = markdown_builder::dump(document, opt);

    EXPECT_NE(text.view().find("* a"_sv), string_view::npos) << text.view().data();
    EXPECT_NE(text.view().find("    * b"_sv), string_view::npos) << text.view().data();
    EXPECT_EQ(dump(parse_doc(text.view())), dump(document));
}
