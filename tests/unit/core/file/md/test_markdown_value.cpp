#include <NeForce/core/file/md/markdown_builder.hpp>
#include <NeForce/core/file/md/markdown_parser.hpp>
#include <NeForce/core/file/md/markdown_value.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
#include <helper/markdown.hpp>
using namespace test;
using namespace neforce;

namespace {
    md_inlines parse_inl(const string_view text, const markdown_parser::option opt = markdown_parser::option{},
                         const markdown_document* document = nullptr) {
        return markdown_parser(string(text), opt).parse_inline(document);
    }

    string dump_parse(const string& text) { return dump(parse_doc(text.view())); }
    md_inline md_text_node(const string_view text) {
        md_inline node;
        node.kind = md_inline_kind::text;
        node.text = text;
        return node;
    }

    md_inlines md_single_text(const string_view text) {
        md_inlines list;
        list.push_back(md_text_node(text));
        return list;
    }

    md_inline md_child_node(const md_inline_kind kind, const string_view text) {
        md_inline node;
        node.kind = kind;
        node.children.push_back(md_text_node(text));
        return node;
    }
} // namespace


TEST(MdParseTest, EmptyAndBlankInputYieldEmptyDocument) {
    EXPECT_TRUE(md_empty(parse_doc("")));
    EXPECT_TRUE(md_empty(parse_doc("\n\n   \n")));
}

TEST(MdParseTest, AtxHeadingsWithOptionalClosingSequence) {
    EXPECT_EQ(dump_parse("# one"), "heading1 [t(\"one\")]\n");
    EXPECT_EQ(dump_parse("### three"), "heading3 [t(\"three\")]\n");
    EXPECT_EQ(dump_parse("####### seven"), "para [t(\"####### seven\")]\n");
    EXPECT_EQ(dump_parse("#nospace"), "para [t(\"#nospace\")]\n");
    EXPECT_EQ(dump_parse("## closed ##"), "heading2 [t(\"closed\")]\n");
}

TEST(MdParseTest, SetextHeadings) {
    EXPECT_EQ(dump_parse("Title\n====="), "heading1 setext [t(\"Title\")]\n");
    EXPECT_EQ(dump_parse("Title\n-----"), "heading2 setext [t(\"Title\")]\n");
    EXPECT_EQ(dump_parse("---\n\n- item"),
              "hr\nlist(ordered=0,start=1,tight=1)\n  item(n=0,task=0,checked=0)\n    para [t(\"item\")]\n");
}

TEST(MdParseTest, SetextHeadingsCanBeDisabled) {
    markdown_parser::option opt;
    opt.setext_headings = false;
    const auto document = parse_doc("Title\n=====", opt);

    // With Setext disabled the underline is ordinary paragraph text.
    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ(document.blocks[0].kind, md_block_kind::paragraph);
    EXPECT_EQ((md_plain_text(document.blocks[0])), "Title =====\n");
}

TEST(MdParseTest, ParagraphSoftAndHardBreaks) {
    EXPECT_EQ(dump_parse("first line\nsecond line"), "para [t(\"first line second line\")]\n");
    EXPECT_EQ(dump_parse("a  \nb"), "para [t(\"a\") br() t(\"b\")]\n");
    EXPECT_EQ(dump_parse("a\\\nb"), "para [t(\"a\") br() t(\"b\")]\n");
}

TEST(MdParseTest, FencedCodeKeepsInfoAndLanguage) {
    const auto document = parse_doc("```cpp extra\nint a = 1;\n```");

    ASSERT_EQ(document.blocks.size(), 1U);
    const auto& code = document.blocks[0];
    EXPECT_EQ(code.kind, md_block_kind::code_block);
    EXPECT_TRUE(code.fenced());
    EXPECT_EQ((code.info()), "cpp extra");
    EXPECT_EQ((code.language()), "cpp");
    EXPECT_EQ((code.literal()), "int a = 1;\n");
}

TEST(MdParseTest, FenceRequiresMatchingLengthAndChar) {
    const auto document = parse_doc("````\n```\nstill code\n````");

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ((document.blocks[0].literal()), "```\nstill code\n");
}

TEST(MdParseTest, UnterminatedFenceConsumesRestOfDocument) {
    const auto document = parse_doc("```\nbody\nmore");

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ((document.blocks[0].literal()), "body\nmore\n");
}

TEST(MdParseTest, IndentedCodeBlockIsRecognized) {
    const auto document = parse_doc("    line one\n    line two");

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ(document.blocks[0].kind, md_block_kind::code_block);
    EXPECT_FALSE(document.blocks[0].fenced());
    EXPECT_EQ((document.blocks[0].literal()), "line one\nline two\n");
}

TEST(MdParseTest, HtmlBlockTypes) {
    const auto comment = parse_doc("<!-- c -->\ntext");
    ASSERT_GE(comment.blocks.size(), 1U);
    EXPECT_EQ(comment.blocks[0].kind, md_block_kind::html_block);
    EXPECT_EQ(comment.blocks[0].html_type(), 2);

    const auto pre = parse_doc("<pre>\ncode\n</pre>\n\nafter");
    ASSERT_EQ(pre.blocks.size(), 2U);
    EXPECT_EQ(pre.blocks[0].html_type(), 1);
    EXPECT_EQ(pre.blocks[1].kind, md_block_kind::paragraph);

    const auto block_tag = parse_doc("<div>\nraw\n</div>");
    ASSERT_EQ(block_tag.blocks.size(), 1U);
    EXPECT_EQ(block_tag.blocks[0].html_type(), 6);

    const auto custom = parse_doc("<custom-tag attr=\"1\">\n\npara");
    ASSERT_EQ(custom.blocks.size(), 2U);
    EXPECT_EQ(custom.blocks[0].html_type(), 7);
}

TEST(MdParseTest, HtmlBlockProcessingInstructionAndDeclaration) {
    const auto pi = parse_doc("<?php echo 1; ?>\n\ntext");
    ASSERT_EQ(pi.blocks.size(), 2U);
    EXPECT_EQ(pi.blocks[0].html_type(), 3);

    const auto declaration = parse_doc("<!DOCTYPE html>\n\ntext");
    ASSERT_EQ(declaration.blocks.size(), 2U);
    EXPECT_EQ(declaration.blocks[0].html_type(), 4);

    const auto cdata = parse_doc("<![CDATA[ raw ]]>\n\ntext");
    ASSERT_EQ(cdata.blocks.size(), 2U);
    EXPECT_EQ(cdata.blocks[0].html_type(), 5);
}

TEST(MdParseTest, HtmlBlockCanBeDisabled) {
    markdown_parser::option opt;
    opt.html_blocks = false;
    const auto document = parse_doc("<div>\nx\n</div>", opt);

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ(document.blocks[0].kind, md_block_kind::paragraph);
}

TEST(MdParseTest, BlockQuoteNestsAndHoldsBlocks) {
    const auto document = parse_doc("> quoted\n> > nested");

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ(document.blocks[0].kind, md_block_kind::block_quote);
    ASSERT_EQ(document.blocks[0].children.size(), 2U);
    EXPECT_EQ(document.blocks[0].children[0].kind, md_block_kind::paragraph);
    EXPECT_EQ(document.blocks[0].children[1].kind, md_block_kind::block_quote);
}

TEST(MdParseTest, BlockQuoteTakesLazyContinuation) {
    const auto document = parse_doc("> first\nsecond");

    ASSERT_EQ(document.blocks.size(), 1U);
    ASSERT_EQ(document.blocks[0].children.size(), 1U);
    EXPECT_EQ((md_plain_text(document.blocks[0].children[0])), "first second\n");
}

TEST(MdParseTest, BlockQuoteCanContainList) {
    const auto document = parse_doc("> - a\n> - b");

    ASSERT_EQ(document.blocks.size(), 1U);
    ASSERT_EQ(document.blocks[0].children.size(), 1U);
    EXPECT_EQ(document.blocks[0].children[0].kind, md_block_kind::list);
    EXPECT_EQ(document.blocks[0].children[0].children.size(), 2U);
}

TEST(MdParseTest, UnorderedListWithNestedList) {
    const auto document = parse_doc("- a\n  - b\n- c");

    ASSERT_EQ(document.blocks.size(), 1U);
    const auto& list = document.blocks[0];
    ASSERT_EQ(list.children.size(), 2U);
    ASSERT_EQ(list.children[0].children.size(), 2U);
    EXPECT_EQ(list.children[0].children[1].kind, md_block_kind::list);
    EXPECT_EQ(list.children[0].children[1].children.size(), 1U);
}

TEST(MdParseTest, OrderedListKeepsStartAndDelimiter) {
    const auto document = parse_doc("3) three\n4) four");

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_TRUE(document.blocks[0].ordered);
    EXPECT_EQ(document.blocks[0].start, 3);
    EXPECT_EQ(document.blocks[0].delimiter, ')');
    ASSERT_EQ(document.blocks[0].children.size(), 2U);
    EXPECT_EQ(document.blocks[0].children[0].number, 3);
    EXPECT_EQ(document.blocks[0].children[1].number, 4);
}

TEST(MdParseTest, ListTypeSwitchStartsNewList) {
    const auto document = parse_doc("- a\n\n1. b");

    ASSERT_EQ(document.blocks.size(), 2U);
    EXPECT_FALSE(document.blocks[0].ordered);
    EXPECT_TRUE(document.blocks[1].ordered);
}

TEST(MdParseTest, ListItemCanContainMultipleBlocks) {
    const auto document = parse_doc("- first\n\n  second paragraph\n\n      indented code");

    ASSERT_EQ(document.blocks.size(), 1U);
    const auto& item = document.blocks[0].children[0];
    ASSERT_EQ(item.children.size(), 3U);
    EXPECT_EQ(item.children[0].kind, md_block_kind::paragraph);
    EXPECT_EQ(item.children[1].kind, md_block_kind::paragraph);
    EXPECT_EQ(item.children[2].kind, md_block_kind::code_block);
    EXPECT_FALSE(document.blocks[0].tight);
}

TEST(MdParseTest, ListItemCanContainQuoteAndCode) {
    const auto document = parse_doc("- item\n\n  > quoted\n\n  ```\n  code\n  ```");

    ASSERT_EQ(document.blocks.size(), 1U);
    const auto& item = document.blocks[0].children[0];
    ASSERT_GE(item.children.size(), 3U);
    EXPECT_EQ(item.children[0].kind, md_block_kind::paragraph);
    EXPECT_EQ(item.children[1].kind, md_block_kind::block_quote);
    EXPECT_EQ(item.children[2].kind, md_block_kind::code_block);
}

TEST(MdParseTest, TightVersusLooseList) {
    const auto tight = parse_doc("- a\n- b");
    ASSERT_EQ(tight.blocks.size(), 1U);
    EXPECT_TRUE(tight.blocks[0].tight);

    const auto loose = parse_doc("- a\n\n- b");
    ASSERT_EQ(loose.blocks.size(), 1U);
    EXPECT_FALSE(loose.blocks[0].tight);
}

TEST(MdParseTest, TaskListItemsAreFlagged) {
    const auto document = parse_doc("- [ ] todo\n- [x] done");

    ASSERT_EQ(document.blocks.size(), 1U);
    ASSERT_EQ(document.blocks[0].children.size(), 2U);
    EXPECT_TRUE(document.blocks[0].children[0].task);
    EXPECT_FALSE(document.blocks[0].children[0].checked);
    EXPECT_TRUE(document.blocks[0].children[1].checked);
    EXPECT_EQ((md_plain_text(document.blocks[0].children[1])), "done\n");
}

TEST(MdParseTest, TildeFenceIsSupported) {
    const auto document = parse_doc("~~~py\nx = 1\n~~~");

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_TRUE(document.blocks[0].fenced());
    EXPECT_EQ(document.blocks[0].fence_char(), '~');
    EXPECT_EQ((document.blocks[0].language()), "py");
}

TEST(MdParseTest, EscapedPipeStaysInsideTableCell) {
    const auto document = parse_doc("| a \\| b | c |\n| --- | --- |\n| 1 | 2 |");

    ASSERT_EQ(document.blocks.size(), 1U);
    ASSERT_EQ(document.blocks[0].header().size(), 2U);
    EXPECT_EQ((md_plain_text(document.blocks[0].header()[0])), "a | b");
}

TEST(MdParseTest, PipeTableWithAlignment) {
    const auto document = parse_doc("| a | b | c |\n| :-- | :-: | --: |\n| 1 | 2 | 3 |");

    ASSERT_EQ(document.blocks.size(), 1U);
    const auto& table = document.blocks[0];
    EXPECT_EQ(table.kind, md_block_kind::table);
    ASSERT_EQ(table.alignments().size(), 3U);
    EXPECT_EQ(table.alignments()[0], md_align::left);
    EXPECT_EQ(table.alignments()[1], md_align::center);
    EXPECT_EQ(table.alignments()[2], md_align::right);
    EXPECT_EQ((md_plain_text(table.header()[1])), "b");
    EXPECT_EQ((md_plain_text(table.rows()[0][2])), "3");
}

TEST(MdParseTest, TableRequiresMatchingDelimiterCount) {
    const auto document = parse_doc("| a | b |\n| --- |\n| 1 | 2 |");

    ASSERT_FALSE(document.blocks.empty());
    EXPECT_EQ(document.blocks[0].kind, md_block_kind::paragraph);
}

TEST(MdParseTest, LinkReferenceDefinitionsAreCollected) {
    const auto document = parse_doc("[ref]: https://example.com \"Title\"\n[other]: <https://x.io>\n\nsee [ref]");

    ASSERT_EQ(document.references.size(), 2U);
    EXPECT_EQ((document.references[0].label), "ref");
    EXPECT_EQ((document.references[0].destination), "https://example.com");
    EXPECT_EQ((document.references[0].title), "Title");
    EXPECT_EQ((document.references[1].destination), "https://x.io");
}

TEST(MdParseTest, ReferenceLinksResolveForward) {
    const auto document = parse_doc("see [text][ref] and [ref] and [ref][]\n\n[ref]: /x");

    ASSERT_FALSE(document.blocks.empty());
    EXPECT_EQ(dump(document.blocks[0].inlines),
              "t(\"see \") link(t(\"text\")->/x) t(\" and \") link(t(\"ref\")->/x) t(\" and \") link(t(\"ref\")->/x)");
}

TEST(MdParseTest, ReferenceDefinitionAcceptsMultiLineForm) {
    const auto document = parse_doc("[a]:\n  /a\n  \"Title a\"\n\n[text][a]\n");

    ASSERT_EQ(document.references.size(), 1U);
    EXPECT_EQ((document.references[0].destination), "/a");
    EXPECT_EQ((document.references[0].title), "Title a");
    EXPECT_EQ(dump(document.blocks[0].inlines), "link(t(\"text\")->/a \"Title a\")");
}

TEST(MdParseTest, MissingReferenceStaysLiteral) {
    const auto document = parse_doc("[nope] and [nope][ref]");

    ASSERT_EQ(document.blocks.size(), 1U);
    EXPECT_EQ(dump(document.blocks[0].inlines), "t(\"[nope] and [nope][ref]\")");
}

TEST(MdParseTest, ReferenceLookupIgnoresCaseAndSpacing) {
    const auto document = parse_doc("[Foo  Bar]: /x\n\n[y]: /y");

    ASSERT_EQ(document.references.size(), 2U);
    EXPECT_NE(md_find_reference(document, string_view("foo bar")), nullptr);
}

TEST(MdParseTest, InlineEmphasisForms) {
    EXPECT_EQ(dump(markdown_parser(string(string_view("a **b** c"))).parse_inline()),
              "t(\"a \") strong(t(\"b\")) t(\" c\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("a *b* c"))).parse_inline()), "t(\"a \") em(t(\"b\")) t(\" c\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("a __b__ c"))).parse_inline()),
              "t(\"a \") strong(t(\"b\")) t(\" c\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("a _b_ c"))).parse_inline()), "t(\"a \") em(t(\"b\")) t(\" c\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("***b***"))).parse_inline()), "em(strong(t(\"b\")))");
}

TEST(MdParseTest, UnderscoreDoesNotEmphasiseInsideWord) {
    EXPECT_EQ(dump(markdown_parser(string(string_view("snake_case_name"))).parse_inline()), "t(\"snake_case_name\")");
}

TEST(MdParseTest, StrikethroughAndItsOption) {
    EXPECT_EQ(dump(markdown_parser(string(string_view("a ~~b~~ c"))).parse_inline()),
              "t(\"a \") del(t(\"b\")) t(\" c\")");

    markdown_parser::option opt;
    opt.strikethrough = false;
    EXPECT_EQ(dump(markdown_parser(string(string_view("~~a~~")), opt).parse_inline()), "t(\"~~a~~\")");
}

TEST(MdParseTest, CodeSpansSupportBacktickRuns) {
    EXPECT_EQ(dump(markdown_parser(string(string_view("a `b` c"))).parse_inline()), "t(\"a \") code(\"b\") t(\" c\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("``a ` b``"))).parse_inline()), "code(\"a ` b\")");
    // One leading and one trailing space are stripped when both are present.
    EXPECT_EQ(dump(markdown_parser(string(string_view("a ` b `"))).parse_inline()), "t(\"a \") code(\"b\")");
}

TEST(MdParseTest, InlineLinksAndImages) {
    EXPECT_EQ(dump(parse_inl(string_view("[label](https://x.io \"title\")"))),
              "link(t(\"label\")->https://x.io \"title\")");
    EXPECT_EQ(dump(parse_inl(string_view("![alt](a.png)"))), "img(\"alt\"->a.png)");
    EXPECT_EQ(dump(parse_inl(string_view("[a [b] c](u)"))), "link(t(\"a [b] c\")->u)");
}

TEST(MdParseTest, AutolinksAndInlineHtml) {
    EXPECT_EQ(dump(markdown_parser(string(string_view("<https://x.io>"))).parse_inline()), "auto(https://x.io)");
    EXPECT_EQ(dump(markdown_parser(string(string_view("<user@example.com>"))).parse_inline()),
              "auto(user@example.com)");
    EXPECT_EQ(dump(markdown_parser(string(string_view("a <b>c</b> d"))).parse_inline()),
              "t(\"a \") html(<b>) t(\"c\") html(</b>) t(\" d\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("a <!-- c --> b"))).parse_inline()),
              "t(\"a \") html(<!-- c -->) t(\" b\")");
}

TEST(MdParseTest, EntitiesAreDecoded) {
    EXPECT_EQ(dump(markdown_parser(string(string_view("a &amp; b"))).parse_inline()), "t(\"a & b\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("&#65;&#x42;"))).parse_inline()), "t(\"AB\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("&unknown;"))).parse_inline()), "t(\"&unknown;\")");

    markdown_parser::option opt;
    opt.entities = false;
    EXPECT_EQ(dump(markdown_parser(string(string_view("&amp;")), opt).parse_inline()), "t(\"&amp;\")");
}

TEST(MdParseTest, BackslashEscapes) {
    EXPECT_EQ(dump(markdown_parser(string(string_view("\\*not em\\*"))).parse_inline()), "t(\"*not em*\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("\\`not code\\`"))).parse_inline()), "t(\"`not code`\")");
}

TEST(MdParseTest, UnclosedMarkersStayLiteral) {
    EXPECT_EQ(dump(markdown_parser(string(string_view("a ** b"))).parse_inline()), "t(\"a ** b\")");
    EXPECT_EQ(dump(markdown_parser(string(string_view("[x]("))).parse_inline()), "t(\"[x](\")");
}

TEST(MdBuildTest, RoundTripsEveryBlockStructure) {
    const string source = "# Title\n"
                          "\n"
                          "Setext\n"
                          "------\n"
                          "\n"
                          "Some **bold**, *italic*, `code`, ~~gone~~, a [link](https://x.io \"t\") and\n"
                          "<https://auto.io> plus <!-- html -->.\n"
                          "\n"
                          "> quoted line\n"
                          ">\n"
                          "> - nested item\n"
                          ">   - deeper\n"
                          "\n"
                          "1. one\n"
                          "2. two\n"
                          "\n"
                          "   second paragraph of two\n"
                          "\n"
                          "- [x] done\n"
                          "- [ ] open\n"
                          "\n"
                          "```cpp\n"
                          "int main() { return 0; }\n"
                          "```\n"
                          "\n"
                          "    indented code\n"
                          "\n"
                          "| h1 | h2 |\n"
                          "| :-- | --: |\n"
                          "| a | b |\n"
                          "\n"
                          "<div>\n"
                          "raw html\n"
                          "</div>\n"
                          "\n"
                          "---\n"
                          "\n"
                          "see [ref]\n"
                          "\n"
                          "[ref]: https://example.com \"Ref Title\"\n";

    const auto document = parse_doc(source.view());
    const string build = (markdown_builder::dump(document));
    const auto reparsed = parse_doc(build.view());

    EXPECT_EQ(dump(document), dump(reparsed)) << "built:\n" << build.data();
}

TEST(MdBuildTest, EscapesTextSoItReparsesIdentically) {
    md_inlines inlines;
    md_inline node;
    node.kind = md_inline_kind::text;
    node.text = "# not a heading *not em* [not link] | pipe & amp";
    inlines.push_back(node);

    const string build = markdown_builder::dump_inline(inlines);
    const auto reparsed = parse_inl(build.view());

    ASSERT_EQ(reparsed.size(), 1U);
    EXPECT_EQ(reparsed[0].kind, md_inline_kind::text);
    EXPECT_EQ((reparsed[0].text), (node.text));
}

TEST(MdBuildTest, BlockStartMarkersAreEscapedInsideParagraphs) {
    md_inlines inlines;
    md_inline node;
    node.kind = md_inline_kind::text;
    node.text = "- looks like a list";
    inlines.push_back(node);

    md_block paragraph;
    paragraph.kind = md_block_kind::paragraph;
    paragraph.inlines = inlines;

    markdown_document document;
    document.blocks.push_back(paragraph);

    const string build = (markdown_builder::dump(document));
    const auto reparsed = parse_doc(build.view());

    ASSERT_EQ(reparsed.blocks.size(), 1U);
    EXPECT_EQ(reparsed.blocks[0].kind, md_block_kind::paragraph);
    EXPECT_EQ((md_plain_text(reparsed.blocks[0])), "- looks like a list\n");
}

TEST(MdBuildTest, LineStartMarkersAreEscapedExactlyOnce) {
    for (const char* sample: {"# heading-like", "*em-like", "_em-like", "|table-like", "- list-like", "+ list-like",
                              "> quote-like", "= underline-like", "1. ordered-like", "1) ordered-like", "plain text"}) {
        md_inlines inlines;
        md_inline node;
        node.kind = md_inline_kind::text;
        node.text = sample;
        inlines.push_back(node);

        md_block paragraph;
        paragraph.kind = md_block_kind::paragraph;
        paragraph.inlines = inlines;
        markdown_document document;
        document.blocks.push_back(paragraph);

        const string text = document.to_string();
        const auto reparsed = parse_doc(text.view());

        ASSERT_EQ(reparsed.blocks.size(), 1U) << sample << " -> " << text.view().data();
        EXPECT_EQ(reparsed.blocks[0].kind, md_block_kind::paragraph) << text.view().data();
        EXPECT_EQ(md_plain_text(reparsed.blocks[0]), string(sample) + "\n") << text.view().data();
    }
}

TEST(MdBuildTest, CodeFenceGrowsToCoverBackticks) {
    const auto document = parse_doc("```\ncode with ``` inside\n```");
    const string build = (markdown_builder::dump(document));

    EXPECT_NE(build.find("````"), string::npos);
    EXPECT_EQ(dump(parse_doc(build.view())), dump(document));
}

TEST(MdBuildTest, ReferencesAreEmitted) {
    const auto document = parse_doc("[a]: /a \"T\"\n\nsee [a]");
    const string build = (markdown_builder::dump(document));

    EXPECT_NE(build.find("[a]: /a \"T\""), string::npos) << build.data();
    EXPECT_EQ(dump(parse_doc(build.view())), dump(document));
}

TEST(MdBuildTest, LooseListKeepsBlankLines) {
    const auto document = parse_doc("- a\n\n- b");
    const string build = (markdown_builder::dump(document));

    EXPECT_NE(build.find("\n\n"), string::npos) << build.data();
    EXPECT_EQ(dump(parse_doc(build.view())), dump(document));
}

TEST(MdValueTest, PlainTextCoversEveryInlineKind) {
    md_link_data link_data{};
    link_data.destination = "/link";
    link_data.title = "Link Title";
    link_data.reference = "ref";
    link_data.children.push_back(md_text_node("L"));
    md_link_data image_data{};
    image_data.destination = "/image.png";
    image_data.alt = "I";

    md_inlines inlines;
    inlines.push_back(md_text_node("T"));
    inlines.push_back(md_child_node(md_inline_kind::strong, "S"));
    inlines.push_back(md_child_node(md_inline_kind::emphasis, "E"));
    inlines.push_back(md_child_node(md_inline_kind::strikethrough, "X"));
    md_inline code;
    code.kind = md_inline_kind::code;
    code.text = "C";
    inlines.push_back(code);
    md_inline autolink;
    autolink.kind = md_inline_kind::autolink;
    autolink.text = "A";
    inlines.push_back(autolink);
    md_inline html;
    html.kind = md_inline_kind::html;
    html.text = "H";
    inlines.push_back(html);
    md_inline line_break;
    line_break.kind = md_inline_kind::line_break;
    inlines.push_back(line_break);
    md_inline link;
    link.kind = md_inline_kind::link;
    link.link = &link_data;
    inlines.push_back(link);
    md_inline image;
    image.kind = md_inline_kind::image;
    image.link = &image_data;
    inlines.push_back(image);

    EXPECT_EQ(md_plain_text(inlines), "TSEXCAH\nLI");
    EXPECT_EQ(md_plain_text(inlines).size(), 10u);
    EXPECT_EQ(md_plain_text(md_inlines{}), "");
}

TEST(MdValueTest, PlainTextCoversEveryBlockKind) {
    md_block paragraph;
    paragraph.kind = md_block_kind::paragraph;
    paragraph.inlines.push_back(md_text_node("para"));
    EXPECT_EQ(md_plain_text(paragraph), "para\n");

    md_block heading;
    heading.kind = md_block_kind::heading;
    heading.level = 2;
    heading.inlines.push_back(md_text_node("head"));
    EXPECT_EQ(md_plain_text(heading), "head\n");

    markdown_document doc;
    md_block code_block;
    code_block.kind = md_block_kind::code_block;
    auto* code = code_block.make_code(doc.arena());
    code->literal = "code\n";
    EXPECT_EQ(md_plain_text(code_block), "code\n");
    code->literal = "no newline";
    EXPECT_EQ(md_plain_text(code_block), "no newline\n");
    code->literal = "";
    EXPECT_EQ(md_plain_text(code_block), "");

    md_block html_block;
    html_block.kind = md_block_kind::html_block;
    auto* html = html_block.make_code(doc.arena());
    html->literal = "<div>";
    EXPECT_EQ(md_plain_text(html_block), "<div>\n");

    md_block break_block;
    break_block.kind = md_block_kind::thematic_break;
    EXPECT_EQ(md_plain_text(break_block), "");

    md_block quote;
    quote.kind = md_block_kind::block_quote;
    md_block quoted_para;
    quoted_para.kind = md_block_kind::paragraph;
    quoted_para.inlines.push_back(md_text_node("quoted"));
    quote.children.push_back(quoted_para);
    EXPECT_EQ(md_plain_text(quote), "quoted\n");

    md_block list;
    list.kind = md_block_kind::list;
    md_block item;
    item.kind = md_block_kind::list_item;
    md_block item_para;
    item_para.kind = md_block_kind::paragraph;
    item_para.inlines.push_back(md_text_node("item"));
    item.children.push_back(item_para);
    list.children.push_back(item);
    EXPECT_EQ(md_plain_text(list), "item\n");

    md_block table;
    table.kind = md_block_kind::table;
    auto* table_data = table.make_table(doc.arena());
    table_data->header.push_back(md_single_text("h1"));
    table_data->header.push_back(md_single_text("h2"));
    md_list<md_inlines> row;
    row.push_back(md_single_text("a"));
    row.push_back(md_single_text("b"));
    table_data->rows.push_back(row);
    EXPECT_EQ(md_plain_text(table), "h1\th2\na\tb\n");
}

TEST(MdValueTest, CloneCopiesEveryInlineKind) {
    md_link_data link_data{};
    link_data.destination = "/link";
    link_data.title = "Link Title";
    link_data.reference = "ref";
    link_data.children.push_back(md_text_node("L"));
    md_link_data image_data{};
    image_data.destination = "/image.png";
    image_data.title = "Img Title";
    image_data.reference = "iref";
    image_data.alt = "I";

    md_inlines source;
    source.push_back(md_text_node(""));
    source.push_back(md_text_node("T"));
    source.push_back(md_child_node(md_inline_kind::strong, "S"));
    source.push_back(md_child_node(md_inline_kind::emphasis, "E"));
    source.push_back(md_child_node(md_inline_kind::strikethrough, "X"));
    md_inline code;
    code.kind = md_inline_kind::code;
    code.text = "C";
    source.push_back(code);
    md_inline autolink;
    autolink.kind = md_inline_kind::autolink;
    autolink.text = "A";
    source.push_back(autolink);
    md_inline html;
    html.kind = md_inline_kind::html;
    html.text = "H";
    source.push_back(html);
    md_inline line_break;
    line_break.kind = md_inline_kind::line_break;
    source.push_back(line_break);
    md_inline link;
    link.kind = md_inline_kind::link;
    link.link = &link_data;
    source.push_back(link);
    md_inline image;
    image.kind = md_inline_kind::image;
    image.link = &image_data;
    source.push_back(image);

    markdown_document doc;
    const md_inlines cloned = doc.clone(source);
    ASSERT_EQ(cloned.size(), source.size());
    EXPECT_EQ(md_plain_text(cloned), "TSEXCAH\nLI");
    EXPECT_TRUE(cloned[0].text.empty());
    EXPECT_EQ(cloned[1].text, string_view("T"));
    EXPECT_EQ(cloned[2].kind, md_inline_kind::strong);
    EXPECT_EQ(cloned[2].children[0].text, string_view("S"));
    EXPECT_EQ(cloned[3].kind, md_inline_kind::emphasis);
    EXPECT_EQ(cloned[3].children[0].text, string_view("E"));
    EXPECT_EQ(cloned[4].kind, md_inline_kind::strikethrough);
    EXPECT_EQ(cloned[4].children[0].text, string_view("X"));
    EXPECT_EQ(cloned[5].kind, md_inline_kind::code);
    EXPECT_EQ(cloned[5].text, string_view("C"));
    EXPECT_EQ(cloned[8].kind, md_inline_kind::line_break);
    EXPECT_EQ(cloned[9].kind, md_inline_kind::link);
    EXPECT_EQ(cloned[9].destination(), string_view("/link"));
    EXPECT_EQ(cloned[9].title(), string_view("Link Title"));
    EXPECT_EQ(cloned[9].reference(), string_view("ref"));
    EXPECT_EQ(cloned[9].link_children()[0].text, string_view("L"));
    EXPECT_EQ(cloned[10].kind, md_inline_kind::image);
    EXPECT_EQ(cloned[10].alt(), string_view("I"));
    EXPECT_EQ(cloned[10].destination(), string_view("/image.png"));
    EXPECT_EQ(cloned[10].title(), string_view("Img Title"));
    EXPECT_EQ(cloned[10].reference(), string_view("iref"));
    EXPECT_EQ(doc.clone(md_inlines{}).size(), 0u);
}

TEST(MdValueTest, CloneCopiesEveryBlockKind) {
    markdown_document source;
    markdown_document target;

    md_block paragraph;
    paragraph.kind = md_block_kind::paragraph;
    paragraph.inlines.push_back(md_text_node("para"));
    const md_block paragraph_clone = target.clone(paragraph);
    EXPECT_EQ(paragraph_clone.kind, md_block_kind::paragraph);
    EXPECT_EQ(md_plain_text(paragraph_clone), "para\n");

    md_block heading;
    heading.kind = md_block_kind::heading;
    heading.level = 3;
    heading.setext = true;
    heading.inlines.push_back(md_text_node("head"));
    const md_block heading_clone = target.clone(heading);
    EXPECT_EQ(heading_clone.kind, md_block_kind::heading);
    EXPECT_EQ(heading_clone.level, 3);
    EXPECT_TRUE(heading_clone.setext);
    EXPECT_EQ(md_plain_text(heading_clone), "head\n");

    md_block code_block;
    code_block.kind = md_block_kind::code_block;
    auto* source_code = code_block.make_code(source.arena());
    source_code->literal = "code\n";
    source_code->info = "cpp extra";
    source_code->language = "cpp";
    source_code->fence_char = '~';
    source_code->fence_length = 4;
    source_code->fenced = true;
    source_code->html_type = 0;
    const md_block code_clone = target.clone(code_block);
    EXPECT_EQ(code_clone.kind, md_block_kind::code_block);
    EXPECT_EQ(code_clone.literal(), string_view("code\n"));
    EXPECT_EQ(code_clone.info(), string_view("cpp extra"));
    EXPECT_EQ(code_clone.language(), string_view("cpp"));
    EXPECT_EQ(code_clone.fence_char(), '~');
    EXPECT_EQ(code_clone.fence_length(), 4);
    EXPECT_TRUE(code_clone.fenced());
    EXPECT_EQ(md_plain_text(code_clone), "code\n");

    md_block html_block;
    html_block.kind = md_block_kind::html_block;
    auto* source_html = html_block.make_code(source.arena());
    source_html->literal = "<div>\n";
    source_html->html_type = 6;
    const md_block html_clone = target.clone(html_block);
    EXPECT_EQ(html_clone.kind, md_block_kind::html_block);
    EXPECT_EQ(html_clone.literal(), string_view("<div>\n"));
    EXPECT_EQ(html_clone.html_type(), 6);
    EXPECT_EQ(md_plain_text(html_clone), "<div>\n");

    md_block break_block;
    break_block.kind = md_block_kind::thematic_break;
    const md_block break_clone = target.clone(break_block);
    EXPECT_EQ(break_clone.kind, md_block_kind::thematic_break);
    EXPECT_EQ(md_plain_text(break_clone), "");

    md_block item;
    item.kind = md_block_kind::list_item;
    item.number = 2;
    item.task = true;
    item.checked = true;
    md_block item_para;
    item_para.kind = md_block_kind::paragraph;
    item_para.inlines.push_back(md_text_node("item"));
    item.children.push_back(item_para);

    md_block list;
    list.kind = md_block_kind::list;
    list.ordered = true;
    list.start = 2;
    list.delimiter = ')';
    list.tight = false;
    list.children.push_back(item);
    const md_block list_clone = target.clone(list);
    EXPECT_EQ(list_clone.kind, md_block_kind::list);
    EXPECT_TRUE(list_clone.ordered);
    EXPECT_EQ(list_clone.start, 2);
    EXPECT_EQ(list_clone.delimiter, ')');
    EXPECT_FALSE(list_clone.tight);
    ASSERT_EQ(list_clone.children.size(), 1u);
    EXPECT_EQ(list_clone.children[0].kind, md_block_kind::list_item);
    EXPECT_EQ(list_clone.children[0].number, 2);
    EXPECT_TRUE(list_clone.children[0].task);
    EXPECT_TRUE(list_clone.children[0].checked);
    EXPECT_EQ(md_plain_text(list_clone), "item\n");

    md_block quote;
    quote.kind = md_block_kind::block_quote;
    quote.children.push_back(item_para);
    const md_block quote_clone = target.clone(quote);
    EXPECT_EQ(quote_clone.kind, md_block_kind::block_quote);
    ASSERT_EQ(quote_clone.children.size(), 1u);
    EXPECT_EQ(md_plain_text(quote_clone), "item\n");

    md_block table;
    table.kind = md_block_kind::table;
    auto* source_table = table.make_table(source.arena());
    source_table->alignments.push_back(md_align::left);
    source_table->alignments.push_back(md_align::right);
    source_table->header.push_back(md_single_text("h1"));
    source_table->header.push_back(md_single_text("h2"));
    md_list<md_inlines> source_row;
    source_row.push_back(md_single_text("a"));
    source_row.push_back(md_single_text("b"));
    source_table->rows.push_back(source_row);
    const md_block table_clone = target.clone(table);
    EXPECT_EQ(table_clone.kind, md_block_kind::table);
    ASSERT_EQ(table_clone.alignments().size(), 2u);
    EXPECT_EQ(table_clone.alignments()[0], md_align::left);
    EXPECT_EQ(table_clone.alignments()[1], md_align::right);
    ASSERT_EQ(table_clone.header().size(), 2u);
    EXPECT_EQ(md_plain_text(table_clone.header()[0]), "h1");
    EXPECT_EQ(md_plain_text(table_clone.header()[1]), "h2");
    ASSERT_EQ(table_clone.rows().size(), 1u);
    ASSERT_EQ(table_clone.rows()[0].size(), 2u);
    EXPECT_EQ(md_plain_text(table_clone.rows()[0][0]), "a");
    EXPECT_EQ(md_plain_text(table_clone.rows()[0][1]), "b");
    EXPECT_EQ(md_plain_text(table_clone), "h1\th2\na\tb\n");
}

TEST(MdValueTest, NormaliseLabelTrimsCollapsesAndLowercases) {
    EXPECT_EQ(md_normalise_label("  Foo   BAR\tBaz  "), "foo bar baz");
    EXPECT_EQ(md_normalise_label(""), "");
    EXPECT_EQ(md_normalise_label("   \t  "), "");
    EXPECT_EQ(md_normalise_label("ALREADY"), "already");
    EXPECT_EQ(md_normalise_label("one two"), "one two");
    EXPECT_EQ(md_normalise_label("x [Y] z"), "x [y] z");
}

TEST(MdValueTest, FindReferenceCoversNormalizedComparisonBranches) {
    markdown_document doc;
    md_reference fallback{};
    fallback.label = "Foo Bar";
    fallback.destination = "/fallback";
    fallback.normalized = "";
    doc.references.push_back(fallback);
    const auto* found = md_find_reference(doc, "  foo   bar ");
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found->destination, string_view("/fallback"));
    EXPECT_EQ(md_find_reference(doc, "foo baz"), nullptr);

    markdown_document normalized_doc;
    md_reference hyphen{};
    hyphen.label = "r0";
    hyphen.normalized = "a-b";
    normalized_doc.references.push_back(hyphen);
    md_reference chars{};
    chars.label = "r1";
    chars.normalized = "ab";
    normalized_doc.references.push_back(chars);
    md_reference spaced{};
    spaced.label = "r2";
    spaced.normalized = "hello world";
    spaced.destination = "/spaced";
    normalized_doc.references.push_back(spaced);
    EXPECT_EQ(md_find_reference(normalized_doc, "a b"), nullptr);
    EXPECT_EQ(md_find_reference(normalized_doc, "az"), nullptr);
    EXPECT_EQ(md_find_reference(normalized_doc, "abc"), nullptr);
    const auto* hit = md_find_reference(normalized_doc, "  HELLO   World  ");
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->destination, string_view("/spaced"));
}

TEST(MdValueTest, FindReferenceBuildsHashIndexForManyReferences) {
    markdown_document doc;
    const char* labels[] = {"ref0", "ref1", "ref2", "ref3", "ref4",  "ref5",
                            "ref6", "ref7", "ref8", "ref9", "ref10", "ref11"};
    for (int i = 0; i < 12; ++i) {
        md_reference reference{};
        reference.label = labels[i];
        reference.destination = "/dest";
        reference.normalized = labels[i];
        doc.references.push_back(reference);
    }
    const auto* hit = md_find_reference(doc, "REF7");
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->destination, string_view("/dest"));
    EXPECT_NE(md_find_reference(doc, "REF7"), nullptr);
    EXPECT_EQ(md_find_reference(doc, "missing"), nullptr);
    for (int i = 0; i < 32; ++i) {
        const string missing_label = "absent" + to_string(i);
        EXPECT_EQ(md_find_reference(doc, missing_label.view()), nullptr);
    }

    markdown_document with_empty;
    for (int i = 0; i < 10; ++i) {
        md_reference reference{};
        reference.label = "raw";
        reference.normalized = i == 5 ? string_view() : string_view("raw");
        with_empty.references.push_back(reference);
    }
    EXPECT_EQ(md_find_reference(with_empty, "raw"), nullptr);
    EXPECT_FALSE(md_empty(with_empty));
}

TEST(MdValueTest, SourceSettersAndMovesPreserveDocument) {
    markdown_document doc;
    doc.set_source(string_view("short text"));
    EXPECT_EQ(doc.source(), string_view("short text"));
    doc.set_source(string_view(""));
    EXPECT_TRUE(doc.source().empty());
    const string long_source("a long owned source text that exceeds small string capacity definitely");
    doc.set_source(string(long_source));
    EXPECT_EQ(doc.source(), long_source.view());
    EXPECT_TRUE(md_empty(doc));

    md_block paragraph;
    paragraph.kind = md_block_kind::paragraph;
    paragraph.inlines.push_back(md_text_node("moved"));
    doc.blocks.push_back(paragraph);
    md_reference reference{};
    reference.label = "r";
    reference.normalized = "r";
    reference.destination = "/d";
    doc.references.push_back(reference);
    EXPECT_FALSE(md_empty(doc));

    markdown_document moved(neforce::move(doc));
    EXPECT_EQ(moved.source(), long_source.view());
    ASSERT_EQ(moved.blocks.size(), 1u);
    EXPECT_EQ(md_plain_text(moved.blocks[0]), "moved\n");
    EXPECT_EQ(md_find_reference(moved, "r")->destination, string_view("/d"));

    markdown_document assigned;
    assigned = neforce::move(moved);
    EXPECT_EQ(assigned.source(), long_source.view());
    ASSERT_EQ(assigned.blocks.size(), 1u);
    EXPECT_EQ(md_plain_text(assigned.blocks[0]), "moved\n");

    markdown_document& alias = assigned;
    assigned = neforce::move(alias);
    ASSERT_EQ(assigned.blocks.size(), 1u);
    EXPECT_EQ(md_plain_text(assigned.blocks[0]), "moved\n");
}
