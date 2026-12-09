#include <NeForce/tui/component/component.hpp>
#include <NeForce/tui/dom/code_block.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include "../tui_snapshot.hpp"
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct fixed_root : component<> {
        element content = element::empty();

        element render() override { return content; }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }
    };
} // namespace


TEST(TuiCodeBlockSnapshotTest, RendersGutterAndHighlighting) {
    code_block_option opt;
    opt.code = "int main() {\n"
               "    // entry point\n"
               "    return 0;\n"
               "}\n";
    opt.language = "cpp";

    fixed_root holder;
    holder.content = code_block(opt);

    headless app(&holder, 30, 6);
    app.render();
    NEFORCE_EXPECT_SNAPSHOT("code_block_cpp", app.plaintext());
}

TEST(TuiCodeBlockTest, GutterNumbersStartFromConfiguredLine) {
    code_block_option opt;
    opt.code = "a\nb";
    opt.start_line = 10;
    opt.background = false;
    opt.left_bar = false;

    const element el = code_block(opt);
    ASSERT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 2U);
    ASSERT_EQ(el.children()[0].kind(), element::kind::rich_text);
    ASSERT_FALSE(el.children()[0].spans().empty());
    EXPECT_EQ(el.children()[0].spans()[0].content, "10 ");
    ASSERT_FALSE(el.children()[1].spans().empty());
    EXPECT_EQ(el.children()[1].spans()[0].content, "11 ");
}

TEST(TuiCodeBlockTest, BackgroundAndLeftBarWrapTheRows) {
    code_block_option opt;
    opt.code = "a\nb";

    const element el = code_block(opt);
    ASSERT_EQ(el.kind(), element::kind::band);
    ASSERT_EQ(el.children().size(), 1U);

    const element& row = el.children()[0];
    ASSERT_EQ(row.kind(), element::kind::hbox);
    ASSERT_EQ(row.children().size(), 3U);
    EXPECT_EQ(row.children()[0].text(), "\xe2\x94\x82");
    EXPECT_EQ(row.children()[2].kind(), element::kind::vbox);
}

TEST(TuiCodeBlockTest, CollapseKeepsHeadAndTailWithSummary) {
    code_block_option opt;
    opt.code = "1\n2\n3\n4\n5\n6\n7\n8";
    opt.collapse_after = 4;
    opt.background = false;
    opt.left_bar = false;

    const element el = code_block(opt);
    ASSERT_EQ(el.kind(), element::kind::vbox);

    bool found_hint = false;
    for (const auto& row: el.children()) {
        if (row.kind() == element::kind::hbox && row.children().size() >= 2) {
            const string& text = row.children()[1].text();
            if (text.view().find("lines hidden"_sv) != string_view::npos) {
                found_hint = true;
            }
        } else if (row.text().view().find("lines hidden"_sv) != string_view::npos) {
            found_hint = true;
        }
    }
    EXPECT_TRUE(found_hint);
}
