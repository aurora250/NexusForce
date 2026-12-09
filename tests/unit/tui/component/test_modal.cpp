#include <NeForce/tui/component/modal.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct focus_test_comp : component_base {
        element render() override { return element::text("f"); }
        bool focusable() const override { return true; }
        void collectPublicFocusable(vector<component_base*>& out) { collect_focusable(out); }
    };
} // namespace


TEST(TuiModalTest, ShowsMainWhenClosed) {
    bool show = false;
    auto main = make_unique<focus_test_comp>();
    auto overlay = make_unique<focus_test_comp>();
    auto* main_raw = main.get();
    auto* overlay_raw = overlay.get();
    auto modal = components::modal(move(main), move(overlay), &show);

    EXPECT_EQ(modal->child_count(), 2u);
    EXPECT_EQ(modal->child_at(0), main_raw);
    EXPECT_EQ(modal->child_at(1), overlay_raw);
}
