#include <NeForce/tui/headless.hpp>
#include <NeForce/tui/reconciler.hpp>
#include <gtest/gtest.h>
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
    };
} // namespace


TEST(TuiReconcilerTest, IdleFrameProducesNoOutput) {
    fixed_root holder;
    holder.content = element::text("hi");

    headless app(&holder, 6, 2);
    app.render();
    app.render();

    EXPECT_TRUE(app.ansi().empty());
}

TEST(TuiReconcilerTest, InvalidateForcesFullRepaint) {
    fixed_root holder;
    holder.content = element::text("hi");

    headless app(&holder, 6, 2);
    app.render();
    app.render();
    EXPECT_TRUE(app.ansi().view().find("\033[2J"_sv) == string_view::npos);

    app.pipeline().invalidate();
    app.render();
    EXPECT_TRUE(app.ansi().view().find("\033[2J"_sv) != string_view::npos);
}

TEST(TuiReconcilerTest, ColorDepthPropagatesToScreenOutput) {
    fixed_root holder;
    tui::style st;
    st.fg = _NEFORCE color{1, 2, 3};
    holder.content = element::text("x", st);

    headless app(&holder, 4, 1);
    app.pipeline().set_color_depth(color_depth::truecolor);
    app.render();
    EXPECT_EQ(app.pipeline().color_depth_mode(), color_depth::truecolor);
    EXPECT_TRUE(app.ansi().view().find("\033[38;2;1;2;3m"_sv) != string_view::npos);

    app.pipeline().set_color_depth(color_depth::ansi16);
    app.render();
    EXPECT_TRUE(app.ansi().view().find("\033[38;2;1;2;3m"_sv) == string_view::npos);
}
