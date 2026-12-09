#include <NeForce/core/file/md/markdown_builder.hpp>
#include <NeForce/core/file/md/markdown_parser.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    string dump(const md_inlines& inlines);

    string dump_node(const md_inline& node) {
        switch (node.kind) {
            case md_inline_kind::text: {
                return string("t(\"") + escape(node.alt()) + "\")";
            }
            case md_inline_kind::strong: {
                return "strong(" + dump(node.children) + ")";
            }
            case md_inline_kind::emphasis: {
                return "em(" + dump(node.children) + ")";
            }
            case md_inline_kind::strikethrough: {
                return "del(" + dump(node.children) + ")";
            }
            case md_inline_kind::code: {
                return string("code(\"") + escape(node.alt()) + "\")";
            }
            case md_inline_kind::link: {
                string result = "link(" + dump(node.link_children()) + "->" + string(node.destination());
                if (!node.title().empty()) {
                    result += " \"" + string(node.title()) + "\"";
                }
                return result + ")";
            }
            case md_inline_kind::image: {
                return string("img(\"") + escape(node.alt()) + "\"->" + string(node.destination()) + ")";
            }
            case md_inline_kind::autolink: {
                return string("auto(") + string(node.text) + ")";
            }
            case md_inline_kind::html: {
                return string("html(") + string(node.text) + ")";
            }
            case md_inline_kind::line_break: {
                return "br()";
            }
        }
        return "?";
    }

    string dump(const md_inlines& inlines) {
        string result;
        for (size_t i = 0; i < inlines.size(); ++i) {
            if (i > 0) {
                result += " ";
            }
            result += dump_node(inlines[i]);
        }
        return result;
    }

    string align_char(const md_align align) {
        switch (align) {
            case md_align::left: {
                return "l";
            }
            case md_align::center: {
                return "c";
            }
            case md_align::right: {
                return "r";
            }
            default: {
                return "-";
            }
        }
    }

    void dump_block(const md_block& block, string& out, int depth);

    string dump_cells(const md_list<md_inlines>& cells) {
        string result;
        for (size_t i = 0; i < cells.size(); ++i) {
            if (i > 0) {
                result += " | ";
            }
            result += dump(cells[i]);
        }
        return result;
    }

    void dump_block(const md_block& block, string& out, const int depth) {
        const string pad(static_cast<size_t>(depth) * 2, ' ');
        switch (block.kind) {
            case md_block_kind::paragraph: {
                out += pad + "para [" + dump(block.inlines) + "]\n";
                break;
            }
            case md_block_kind::heading: {
                out += pad + "heading" + to_string(static_cast<int64_t>(block.level)) +
                       (block.setext ? " setext" : "") + " [" + dump(block.inlines) + "]\n";
                break;
            }
            case md_block_kind::code_block: {
                out += pad + "code(fenced=" + to_string(static_cast<int64_t>(block.fenced())) +
                       ",lang=" + (block.language()) + ",info=" + (block.info()) + ") [" + escape((block.literal())) +
                       "]\n";
                break;
            }
            case md_block_kind::html_block: {
                out += pad + "html" + to_string(static_cast<int64_t>(block.html_type())) + " [" +
                       escape((block.literal())) + "]\n";
                break;
            }
            case md_block_kind::thematic_break: {
                out += pad + "hr\n";
                break;
            }
            case md_block_kind::block_quote: {
                out += pad + "quote\n";
                for (const auto& child: block.children) {
                    dump_block(child, out, depth + 1);
                }
                break;
            }
            case md_block_kind::list: {
                out += pad + "list(ordered=" + to_string(static_cast<int64_t>(block.ordered)) +
                       ",start=" + to_string(static_cast<int64_t>(block.start)) +
                       ",tight=" + to_string(static_cast<int64_t>(block.tight)) + ")\n";
                for (const auto& item: block.children) {
                    dump_block(item, out, depth + 1);
                }
                break;
            }
            case md_block_kind::list_item: {
                out += pad + "item(n=" + to_string(static_cast<int64_t>(block.number)) +
                       ",task=" + to_string(static_cast<int64_t>(block.task)) +
                       ",checked=" + to_string(static_cast<int64_t>(block.checked)) + ")\n";
                for (const auto& child: block.children) {
                    dump_block(child, out, depth + 1);
                }
                break;
            }
            case md_block_kind::table: {
                out += pad + "table align=";
                for (const auto& align: block.alignments()) {
                    out += align_char(align);
                }
                out += " header=[" + dump_cells(block.header()) + "]\n";
                for (const auto& row: block.rows()) {
                    out += pad + "  row=[" + dump_cells(row) + "]\n";
                }
                break;
            }
        }
    }

    string dump(const markdown_document& document) {
        string out;
        for (const auto& block: document.blocks) {
            dump_block(block, out, 0);
        }
        return out;
    }

    markdown_document parse_doc(const string_view text, const markdown_parser::option opt = markdown_parser::option{}) {
        return markdown_parser(string(text), opt).parse();
    }
} // namespace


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
