#ifndef NEFORCE_TESTS_MARKDOWN_HELPER_HPP__
#define NEFORCE_TESTS_MARKDOWN_HELPER_HPP__
#include <NeForce/core/file/md/markdown_parser.hpp>
#include <NeForce/core/file/md/markdown_value.hpp>
#include <NeForce/core/string/to_string.hpp>
namespace test {
    using namespace neforce;

    inline markdown_document parse_doc(const string_view text,
                                       const markdown_parser::option opt = markdown_parser::option{}) {
        return markdown_parser(string(text), opt).parse();
    }

    inline string dump(const md_inlines& inlines);

    inline string dump_node(const md_inline& node) {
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

    inline string dump(const md_inlines& inlines) {
        string result;
        for (size_t i = 0; i < inlines.size(); ++i) {
            if (i > 0) {
                result += " ";
            }
            result += dump_node(inlines[i]);
        }
        return result;
    }

    inline string align_char(const md_align align) {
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

    inline string dump_cells(const md_list<md_inlines>& cells) {
        string result;
        for (size_t i = 0; i < cells.size(); ++i) {
            if (i > 0) {
                result += " | ";
            }
            result += dump(cells[i]);
        }
        return result;
    }

    inline void dump_block(const md_block& block, string& out, const int depth) {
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

    inline string dump(const markdown_document& document) {
        string out;
        for (const auto& block: document.blocks) {
            dump_block(block, out, 0);
        }
        return out;
    }
} // namespace test
#endif // NEFORCE_TESTS_MARKDOWN_HELPER_HPP__
